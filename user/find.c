#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"
#include "kernel/param.h"

// 获取路径中的最后一个文件名（例如 "a/b/c" -> "c"）
char* fmtname(char* path) {
  char* p;
  for (p = path + strlen(path); p >= path && *p != '/'; p--);
  return p + 1;
}

// 递归查找主函数
void find(char* path, char* target, char** exec_argv, int exec_idx) {
  char buf[512], * p;
  int fd;
  struct dirent de;
  struct stat st;

  if ((fd = open(path, 0)) < 0) {
    fprintf(2, "find: cannot open %s\n", path);
    return;
  }

  if (fstat(fd, &st) < 0) {
    fprintf(2, "find: cannot stat %s\n", path);
    close(fd);
    return;
  }

  switch (st.type) {
  case T_FILE:
  case T_DEVICE:
    // 如果文件名匹配目标文件名
    if (strcmp(fmtname(path), target) == 0) {
      if (exec_idx != -1) {
        // 执行 exec 参数指定命令: cmd [args...] filepath
        if (fork() == 0) {
          exec_argv[exec_idx] = path; // 将最后一个参数设为找到的文件路径
          exec(exec_argv[0], exec_argv);
          fprintf(2, "find: exec %s failed\n", exec_argv[0]);
          exit(1);
        }
        wait(0);
      }
      else {
        // 没有 -exec 选项则直接打印文件路径
        printf("%s\n", path);
      }
    }
    break;

  case T_DIR:
    if (strlen(path) + 1 + DIRSIZ + 1 > sizeof(buf)) {
      printf("find: path too long\n");
      break;
    }
    strcpy(buf, path);
    p = buf + strlen(buf);
    *p++ = '/';

    while (read(fd, &de, sizeof(de)) == sizeof(de)) {
      if (de.inum == 0)
        continue;

      // 跳过 "." 和 ".." 目录，防止死循环递归
      if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
        continue;

      memmove(p, de.name, DIRSIZ);
      p[DIRSIZ] = 0;

      // 递归进入子目录/检查子文件
      find(buf, target, exec_argv, exec_idx);
    }
    break;
  }
  close(fd);
}

int main(int argc, char* argv[]) {
  if (argc < 3) {
    fprintf(2, "Usage: find <path> <target_filename> [-exec cmd ...]\n");
    exit(1);
  }

  char* path = argv[1];
  char* target = argv[2];

  char* exec_argv[MAXARG];
  int exec_idx = -1;

  // 解析是否带有 -exec 参数
  if (argc > 3 && strcmp(argv[3], "-exec") == 0) {
    if (argc < 5) {
      fprintf(2, "Usage: find <path> <target> -exec <cmd> [args...]\n");
      exit(1);
    }

    // 构建传给 exec 的参数列表
    int j = 0;
    for (int i = 4; i < argc; i++) {
      exec_argv[j++] = argv[i];
    }
    exec_idx = j;
    exec_argv[j + 1] = 0; 
  }

  find(path, target, exec_argv, exec_idx);
  exit(0);
}
