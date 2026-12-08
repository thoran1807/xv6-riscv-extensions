// Prints where a symbolic link points.

#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  struct stat st;
  char target[MAXPATH];
  int fd, n;

  if (argc != 2) {
    fprintf(2, "Usage: readlink path\n");
    exit(1);
  }
  if ((fd = open(argv[1], O_RDONLY | O_NOFOLLOW)) < 0) {
    fprintf(2, "readlink: cannot open %s\n", argv[1]);
    exit(1);
  }
  if (fstat(fd, &st) < 0 || st.type != T_SYMLINK) {
    fprintf(2, "readlink: %s is not a symbolic link\n", argv[1]);
    exit(1);
  }
  if ((n = read(fd, target, sizeof(target) - 1)) < 0) {
    fprintf(2, "readlink: cannot read %s\n", argv[1]);
    exit(1);
  }
  target[n] = '\0';
  printf("%s\n", target);
  exit(0);
}
