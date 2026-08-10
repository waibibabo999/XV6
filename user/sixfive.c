#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

void process_file(int fd) {
  char c;
  int in_token = 0;    // 当前是否在读取某个 Token
  int is_valid = 1;    // 当前 Token 是否纯由数字组成
  int has_digits = 0;  // 当前 Token 是否包含至少一个数字
  int val = 0;         // 当前 Token 解析出的数值

  while (read(fd, &c, 1) > 0) {
    // 使用 strchr 检查字符是否属于指定的分隔符集合 " -\r\t\n./,"
    if (strchr(" -\r\t\n./,", c) != 0) {
      if (in_token) {
        if (is_valid && has_digits) {
          if (val % 5 == 0 || val % 6 == 0) {
            printf("%d\n", val);
          }
        }
        in_token = 0;
        is_valid = 1;
        has_digits = 0;
        val = 0;
      }
    }
    else {
      in_token = 1;
      if (c >= '0' && c <= '9') {
        val = val * 10 + (c - '0');
        has_digits = 1;
      }
      else {
        is_valid = 0;
      }
    }
  }

  // 处理文件结尾（EOF 视作隐式分隔符）
  if (in_token && is_valid && has_digits) {
    if (val % 5 == 0 || val % 6 == 0) {
      printf("%d\n", val);
    }
  }
}

int main(int argc, char* argv[]) {
  if (argc < 2) {
    process_file(0);
  }
  else {
    for (int i = 1; i < argc; i++) {
      int fd = open(argv[i], O_RDONLY);
      if (fd < 0) {
        fprintf(2, "sixfive: cannot open %s\n", argv[i]);
        continue;
      }
      process_file(fd);
      close(fd);
    }
  }
  exit(0);
}
