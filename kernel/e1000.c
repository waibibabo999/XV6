#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "e1000_dev.h"

#define TX_RING_SIZE 16
static struct tx_desc tx_ring[TX_RING_SIZE] __attribute__((aligned(16)));
static char* tx_bufs[TX_RING_SIZE]; // 修复：增加用于追踪发送缓冲区的指针数组

#define RX_RING_SIZE 16
static struct rx_desc rx_ring[RX_RING_SIZE] __attribute__((aligned(16)));
static char* rx_bufs[RX_RING_SIZE]; // 修复：增加用于追踪接收缓冲区的指针数组

// remember where the e1000's registers live.
static volatile uint32* regs;

struct spinlock e1000_lock;

void
e1000_init(uint32* xregs)
{
  int i;

  initlock(&e1000_lock, "e1000");

  regs = xregs;

  // Reset the device
  regs[E1000_IMS] = 0; // disable interrupts
  regs[E1000_CTL] |= E1000_CTL_RST;
  regs[E1000_IMS] = 0; // redisable interrupts
  __sync_synchronize();

  // [E1000 14.5] Transmit initialization
  memset(tx_ring, 0, sizeof(tx_ring));
  for (i = 0; i < TX_RING_SIZE; i++) {
    tx_ring[i].status = E1000_TXD_STAT_DD;
    tx_ring[i].addr = 0;
    tx_bufs[i] = 0;
  }
  regs[E1000_TDBAL] = (uint64)tx_ring;
  if (sizeof(tx_ring) % 128 != 0)
    panic("e1000");
  regs[E1000_TDLEN] = sizeof(tx_ring);
  regs[E1000_TDH] = regs[E1000_TDT] = 0;

  // [E1000 14.4] Receive initialization
  memset(rx_ring, 0, sizeof(rx_ring));
  for (i = 0; i < RX_RING_SIZE; i++) {
    char* b = kalloc(); // 修复：保存 kalloc 分配的指针
    if (!b)
      panic("e1000");
    rx_bufs[i] = b;
    rx_ring[i].addr = (uint64)b;
  }
  regs[E1000_RDBAL] = (uint64)rx_ring;
  if (sizeof(rx_ring) % 128 != 0)
    panic("e1000");
  regs[E1000_RDH] = 0;
  regs[E1000_RDT] = RX_RING_SIZE - 1;
  regs[E1000_RDLEN] = sizeof(rx_ring);

  // filter by qemu's MAC address, 52:54:00:12:34:56
  regs[E1000_RA] = 0x12005452;
  regs[E1000_RA + 1] = 0x5634 | (1 << 31);
  // multicast table
  for (int i = 0; i < 4096 / 32; i++)
    regs[E1000_MTA + i] = 0;

  // transmitter control bits.
  regs[E1000_TCTL] = E1000_TCTL_EN |  // enable
    E1000_TCTL_PSP |                  // pad short packets
    (0x10 << E1000_TCTL_CT_SHIFT) |   // collision stuff
    (0x40 << E1000_TCTL_COLD_SHIFT);
  regs[E1000_TIPG] = 10 | (8 << 10) | (6 << 20); // inter-pkt gap

  // receiver control bits.
  regs[E1000_RCTL] = E1000_RCTL_EN | // enable receiver
    E1000_RCTL_BAM |                 // enable broadcast
    E1000_RCTL_SZ_2048 |             // 2048-byte rx buffers
    E1000_RCTL_SECRC;                // strip CRC

  // ask e1000 for receive interrupts.
  regs[E1000_RDTR] = 0; // interrupt after every received packet (no timer)
  regs[E1000_RADV] = 0; // interrupt after every packet (no timer)
  regs[E1000_IMS] = (1 << 7); // RXDW -- Receiver Descriptor Write Back
}

int
e1000_transmit(char* buf, int len)
{
  acquire(&e1000_lock);

  // 1. 获取下一个准备写入的发送描述符索引 (TDT)
  uint32 idx = regs[E1000_TDT];

  // 2. 检查硬件是否处理完了该描述符上的上一次发送操作
  if ((tx_ring[idx].status & E1000_TXD_STAT_DD) == 0) {
    release(&e1000_lock);
    return -1; // 缓冲区已满
  }

  // 3. 释放之前占用该描述符的内存缓冲区
  if (tx_bufs[idx]) {
    kfree(tx_bufs[idx]);
    tx_bufs[idx] = 0;
  }

  // 4. 将新的 buf 信息填充到描述符中
  tx_bufs[idx] = buf;
  tx_ring[idx].addr = (uint64)buf;
  tx_ring[idx].length = len;
  tx_ring[idx].cmd = E1000_TXD_CMD_EOP | E1000_TXD_CMD_RS;

  // 5. 更新 TDT 寄存器，指向下一个位置
  regs[E1000_TDT] = (idx + 1) % TX_RING_SIZE;

  release(&e1000_lock);
  return 0;
}

static void
e1000_recv(void)
{
  acquire(&e1000_lock); // 修复：加锁保护硬件及数组状态

  uint32 idx = (regs[E1000_RDT] + 1) % RX_RING_SIZE;

  // 循环处理所有设置了 DD 位的描述符
  while (rx_ring[idx].status & E1000_RXD_STAT_DD) {
    char* buf = rx_bufs[idx];
    int len = rx_ring[idx].length;

    // 分配一个新的内存页补给该描述符
    char* new_buf = kalloc();
    if (new_buf == 0) {
      panic("e1000_recv: kalloc failed");
    }

    rx_bufs[idx] = new_buf;
    rx_ring[idx].addr = (uint64)new_buf;
    rx_ring[idx].status = 0; // 清除 DD 位

    // 更新 RDT 寄存器
    regs[E1000_RDT] = idx;

    // 将数据包交付给协议栈 (注意：net_rx 内部会在处理完或丢包时负责 kfree(buf))
    release(&e1000_lock);
    net_rx(buf, len);
    acquire(&e1000_lock);

    // 移动到下一个描述符
    idx = (regs[E1000_RDT] + 1) % RX_RING_SIZE;
  }

  release(&e1000_lock);
}

void
e1000_intr(void)
{
  regs[E1000_ICR] = 0xffffffff;
  e1000_recv();
}
