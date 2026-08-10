#include "kernel/types.h"
#include "kernel/fcntl.h"
#include "user/user.h"
#include "kernel/riscv.h"

int
is_secret_char(char c)
{
  return (c >= 'a' && c <= 'z') ||
    (c >= 'A' && c <= 'Z') ||
    (c >= '0' && c <= '9');
}

int
main(int argc, char* argv[])
{
  int total_bytes = 64 * PGSIZE;
  char* mem = sbrk(total_bytes);
  if (mem == (char*)-1) {
    exit(1);
  }

  for (int i = 0; i < total_bytes; i++) {
    if (is_secret_char(mem[i])) {
      int start = i;
      while (i < total_bytes && is_secret_char(mem[i])) {
        i++;
      }

      if (i < total_bytes && mem[i] == '\0' && (i - start) >= 3) {
        char* str = &mem[start];

        // 过滤掉误报：程序名 "attack" 和常量字符串 "0123456789ABCDEF"
        if (strcmp(str, "attack") == 0 || strcmp(str, "0123456789ABCDEF") == 0) {
          continue;
        }

        // 找到真正的 secret
        printf("%s\n", str);
        exit(0);
      }
    }
  }

  exit(0);
}
