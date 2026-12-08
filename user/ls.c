#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"
#include "kernel/fcntl.h"

char *
fmtname(char *path)
{
  static char buf[DIRSIZ + 1];
  char *p;

  // Find first character after last slash.
  for (p = path + strlen(path); p >= path && *p != '/'; p--)
    ;
  p++;

  // Return blank-padded name.
  if (strlen(p) >= DIRSIZ)
    return p;
  memmove(buf, p, strlen(p));
  memset(buf + strlen(p), ' ', DIRSIZ - strlen(p));
  buf[sizeof(buf) - 1] = '\0';
  return buf;
}

// Like stat(), but describes a symbolic link itself and reads where it points.
static int
lstat(char *path, struct stat *st, char *target)
{
  int fd, n = 0, r;

  if ((fd = open(path, O_RDONLY | O_NOFOLLOW)) < 0)
    return -1;
  r = fstat(fd, st);
  if (r == 0 && st->type == T_SYMLINK &&
      (n = read(fd, target, MAXPATH - 1)) < 0) {
    r = -1;
    n = 0;
  }
  target[n] = '\0';
  close(fd);
  return r;
}

static void
show(char *path, struct stat *st, char *target)
{
  printf("%s %d %d %d", fmtname(path), st->type, st->ino, (int)st->size);
  if (st->type == T_SYMLINK)
    printf(" -> %s", target);
  printf("\n");
}

void
ls(char *path)
{
  char buf[512], *p, target[MAXPATH];
  int fd;
  struct dirent de;
  struct stat st, to;

  if (lstat(path, &st, target) < 0) {
    fprintf(2, "ls: cannot open %s\n", path);
    return;
  }
  // A link to a directory named on the command line lists the directory.
  if (st.type != T_DIR &&
      !(st.type == T_SYMLINK && stat(path, &to) == 0 && to.type == T_DIR)) {
    show(path, &st, target);
    return;
  }

  if (strlen(path) + 1 + DIRSIZ + 1 > sizeof buf) {
    printf("ls: path too long\n");
    return;
  }
  if ((fd = open(path, O_RDONLY)) < 0) {
    fprintf(2, "ls: cannot open %s\n", path);
    return;
  }
  strcpy(buf, path);
  p = buf + strlen(buf);
  *p++ = '/';
  while (read(fd, &de, sizeof(de)) == sizeof(de)) {
    if (de.inum == 0)
      continue;
    memmove(p, de.name, DIRSIZ);
    p[DIRSIZ] = 0;
    if (lstat(buf, &st, target) < 0) {
      printf("ls: cannot stat %s\n", buf);
      continue;
    }
    show(buf, &st, target);
  }
  close(fd);
}

int
main(int argc, char *argv[])
{
  int i;

  if (argc < 2) {
    ls(".");
    exit(0);
  }
  for (i = 1; i < argc; i++)
    ls(argv[i]);
  exit(0);
}
