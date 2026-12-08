#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  int soft = argc > 1 && strcmp(argv[1], "-s") == 0;

  if (argc != 3 + soft) {
    fprintf(2, "Usage: ln [-s] target path\n");
    exit(1);
  }
  char *target = argv[1 + soft], *path = argv[2 + soft];
  if ((soft ? symlink(target, path) : link(target, path)) < 0) {
    fprintf(2, "ln %s %s: failed\n", target, path);
    exit(1);
  }
  exit(0);
}
