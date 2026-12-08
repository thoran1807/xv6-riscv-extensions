// Checks symbolic links: where they resolve, what refuses to follow or write
// them, and that creating and removing them leaks nothing.

#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/stat.h"
#include "kernel/fs.h"
#include "kernel/fcntl.h"
#include "user/user.h"

static void
check(int ok, char *what)
{
  if (!ok) {
    printf("symlinkcheck: FAILED: %s\n", what);
    exit(1);
  }
}

static void
put(char *path, char *text)
{
  int fd = open(path, O_CREATE | O_TRUNC | O_WRONLY);
  check(fd >= 0, "create a file");
  check(write(fd, text, strlen(text)) == strlen(text), "write a file");
  close(fd);
}

// Does opening path give exactly this text?
static int
holds(char *path, char *text)
{
  char buf[MAXPATH + 1];
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return 0;
  int n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (n < 0)
    return 0;
  buf[n] = '\0';
  return strcmp(buf, text) == 0;
}

static int
opens(char *path, int mode)
{
  int fd = open(path, mode);
  if (fd < 0)
    return 0;
  close(fd);
  return 1;
}

// Is path itself a link pointing at target?
static int
points(char *path, char *target)
{
  struct stat st;
  char buf[MAXPATH + 1];
  int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return 0;
  int n = fstat(fd, &st) == 0 && st.type == T_SYMLINK
              ? read(fd, buf, sizeof(buf) - 1)
              : -1;
  close(fd);
  if (n < 0)
    return 0;
  buf[n] = '\0';
  return strcmp(buf, target) == 0;
}

static void
link_to(char *target, char *path)
{
  check(symlink(target, path) == 0, path);
}

static void
remove(char *path)
{
  check(unlink(path) == 0, path);
}

static void
follow(void)
{
  put("f", "one");
  link_to("f", "l");
  check(holds("l", "one"), "read through a link");
  put("l", "two");
  check(holds("f", "two"), "write through a link");
  check(points("l", "f"), "the link itself is unchanged");
  remove("l");
  remove("f");
}

// A relative target is found from the link's directory, not the caller's.
static void
relative_targets(void)
{
  check(mkdir("d") == 0 && mkdir("d/e") == 0, "mkdir");
  put("f", "outer");
  put("d/f", "inner");
  link_to("f", "d/l");
  check(holds("d/l", "inner"), "target beside the link");
  link_to("../f", "d/up");
  check(holds("d/up", "outer"), "target above the link");
  link_to("../l", "d/e/two");
  check(holds("d/e/two", "inner"), "link to a link in another directory");
  link_to("/slc/f", "d/abs");
  check(holds("d/abs", "outer"), "absolute target");
  check(chdir("d/e") == 0, "chdir");
  check(holds("two", "inner") && holds("../up", "outer"), "from elsewhere");
  check(chdir("../..") == 0, "chdir back");
  remove("d/e/two");
  remove("d/e");
  remove("d/abs");
  remove("d/up");
  remove("d/l");
  remove("d/f");
  remove("d");
  remove("f");
}

static void
directory_links(void)
{
  check(mkdir("real") == 0, "mkdir");
  put("real/f", "data");
  link_to("real", "d");
  check(holds("d/f", "data"), "through a directory link");
  check(opens("d", O_RDONLY), "open the directory through the link");
  check(!opens("d", O_WRONLY), "a directory cannot be written");
  put("d/new", "made");
  check(holds("real/new", "made"), "create through a directory link");
  check(chdir("d") == 0 && holds("f", "data"), "chdir through a link");
  check(chdir("..") == 0 && holds("real/f", "data"), "back out");
  check(mkdir("d") < 0, "mkdir over a link");
  remove("d/new");
  remove("d/f");
  remove("d");
  remove("real");
}

static void
chains(void)
{
  char name[] = "c0", previous[] = "c0";

  put("c0", "end");
  for (int i = 1; i <= MAXSYMLINKS + 1; i++) {
    name[1] = 'a' + i;
    link_to(previous, name);
    previous[1] = name[1];
  }
  name[1] = 'a' + MAXSYMLINKS;
  check(holds(name, "end"), "as many links as allowed");
  name[1] = 'a' + MAXSYMLINKS + 1;
  check(!opens(name, O_RDONLY), "one link too many");
  for (int i = 1; i <= MAXSYMLINKS + 1; i++) {
    name[1] = 'a' + i;
    remove(name);
  }
  remove("c0");

  link_to("self", "self");
  link_to("b", "a");
  link_to("a", "b");
  check(!opens("self", O_RDONLY) && !opens("a", O_RDONLY), "a loop");
  check(!opens("a/x", O_RDONLY) && !opens("a", O_CREATE | O_RDWR), "in a loop");
  remove("self");
  remove("a");
  remove("b");
}

static void
dangling(void)
{
  check(mkdir("d") == 0, "mkdir");
  link_to("made", "d/l");
  check(!opens("d/l", O_RDONLY), "open of a dangling link");
  check(opens("d/l", O_RDONLY | O_NOFOLLOW), "the link itself still opens");
  put("d/l", "now");
  check(holds("d/made", "now"), "O_CREATE makes the target, beside the link");
  check(points("d/l", "made"), "and keeps the link");
  remove("d/made");
  link_to("missing/file", "l");
  check(!opens("l", O_CREATE | O_RDWR), "target in a missing directory");
  remove("l");
  remove("d/l");
  remove("d");
}

static void
nofollow(void)
{
  put("f", "keep");
  link_to("f", "l");
  check(points("l", "f"), "read the link");
  check(!opens("l", O_WRONLY | O_NOFOLLOW), "write a link");
  check(!opens("l", O_RDWR | O_NOFOLLOW), "read and write a link");
  check(!opens("l", O_TRUNC | O_NOFOLLOW), "truncate a link");
  check(!opens("l", O_CREATE | O_NOFOLLOW), "create over a link");
  check(points("l", "f") && holds("f", "keep"), "nothing changed");
  check(opens("f", O_RDWR | O_NOFOLLOW), "a plain file is unaffected");
  check(mkdir("d") == 0 && opens("d", O_RDONLY | O_NOFOLLOW),
        "a directory is unaffected");
  remove("d");
  remove("l");
  remove("f");
}

static void
bad_arguments(void)
{
  char longest[MAXPATH + 1];

  put("f", "x");
  check(mkdir("d") == 0, "mkdir");
  link_to("f", "l");
  check(symlink("y", "f") < 0 && holds("f", "x"), "over a file");
  check(symlink("y", "d") < 0, "over a directory");
  check(symlink("y", "l") < 0 && points("l", "f"), "over a link");
  check(symlink("", "e") < 0, "empty target");
  check(symlink("y", "no/such") < 0, "missing directory");
  check(symlink((char *)0x3fffffffffULL, "e") < 0, "bad target address");

  memset(longest, 'a', sizeof(longest));
  longest[MAXPATH] = '\0';
  check(symlink(longest, "e") < 0, "target too long");
  longest[MAXPATH - 1] = '\0';
  link_to(longest, "e");
  check(points("e", longest), "longest target");
  check(!opens("e/x", O_RDONLY), "expansion longer than a path");
  check(!opens("e", O_RDONLY), "nothing there");
  remove("e");

  // A target and a remainder that fit separately but not together, naming a
  // file that does exist: it must be refused, not squeezed in.
  char deep[MAXPATH], rest[MAXPATH];
  int n = 0, m = 0;
  while (n < 120) {
    deep[n++] = '.';
    deep[n++] = '/';
  }
  strcpy(deep + n, "d");
  strcpy(rest, "e/");
  for (m = 2; m < 42; m += 2)
    strcpy(rest + m, "./");
  strcpy(rest + m, "g");
  put("d/g", "x");
  link_to(deep, "e");
  check(holds("e/g", "x"), "a long expansion that fits");
  check(!opens(rest, O_RDONLY), "expansion that does not fit");
  remove("e");
  remove("d/g");
  remove("l");
  remove("d");
  remove("f");
}

// unlink() and link() act on a link, never on its target.
static void
removal(void)
{
  put("f", "stays");
  link_to("f", "l");
  check(link("l", "hard") == 0 && points("hard", "f"), "hard link to a link");
  remove("l");
  remove("hard");
  check(holds("f", "stays"), "target survives");
  link_to("f", "l");
  remove("f");
  check(!opens("l", O_RDONLY) && points("l", "f"), "link survives its target");
  remove("l");

  // More links than there are inodes: each one must be freed.
  for (int i = 0; i < 300; i++) {
    link_to("anywhere", "again");
    remove("again");
  }

  // More files than the kernel can hold in memory at once, each reopened with
  // O_CREATE: a lookup that kept a reference would use up the inode table.
  char name[] = "n00";
  for (int i = 0; i < 2 * NINODE; i++) {
    name[1] = 'a' + i / 26;
    name[2] = 'a' + i % 26;
    put(name, "x");
    check(opens(name, O_CREATE | O_RDWR), "reopen");
    remove(name);
  }
}

static void
exec_through_link(void)
{
  int fds[2], status = -1;
  char buf[16];
  char *args[] = {"echo", "ran", 0};

  link_to("/echo", "e");
  check(pipe(fds) == 0, "pipe");
  int pid = fork();
  check(pid >= 0, "fork");
  if (pid == 0) {
    close(1);
    dup(fds[1]);
    close(fds[0]);
    close(fds[1]);
    exec("e", args);
    exit(1);
  }
  close(fds[1]);
  int n = 0, got;
  while (n < sizeof(buf) - 1 &&
         (got = read(fds[0], buf + n, sizeof(buf) - 1 - n)) > 0)
    n += got;
  buf[n] = '\0';
  close(fds[0]);
  check(wait(&status) == pid && status == 0, "exec through a link");
  check(strcmp(buf, "ran\n") == 0, "and the program ran");
  remove("e");
}

// Links are replaced while others follow them: opens may fail, but whatever
// opens must be one of the two targets, and the kernel must not deadlock.
static void
contention(void)
{
  int status;

  check(mkdir("d") == 0, "mkdir");
  put("d/x", "x");
  put("d/y", "y");
  for (int c = 0; c < 4; c++) {
    int pid = fork();
    check(pid >= 0, "fork");
    if (pid == 0) {
      for (int i = 0; i < 60; i++) {
        if (c < 2) {
          unlink("d/l");
          symlink(i % 2 ? "x" : "../d/y", "d/l");
        } else {
          int fd = open("d/l", O_RDONLY);
          if (fd >= 0) {
            char byte;
            check(read(fd, &byte, 1) == 1 && (byte == 'x' || byte == 'y'),
                  "opened something else");
            close(fd);
          }
        }
      }
      exit(0);
    }
  }
  for (int c = 0; c < 4; c++)
    check(wait(&status) >= 0 && status == 0, "a child failed");
  unlink("d/l");
  remove("d/x");
  remove("d/y");
  remove("d");
}

// With no block left for the target, no half-made link may appear.
static void
full_disk(void)
{
  static char block[BSIZE];
  char name[] = "big0";
  int files = 0;

  for (int full = 0; !full && files < 20; files++) {
    name[3] = 'a' + files;
    int fd = open(name, O_CREATE | O_WRONLY);
    check(fd >= 0, "create");
    for (int i = 0; i < MAXFILE; i++) {
      if (write(fd, block, BSIZE) != BSIZE) {
        full = i < MAXFILE - 1;
        break;
      }
    }
    close(fd);
  }
  check(symlink("target", "nospace") < 0, "link on a full disk");
  check(!opens("nospace", O_RDONLY | O_NOFOLLOW), "half-made link");
  for (int i = 0; i < files; i++) {
    name[3] = 'a' + i;
    remove(name);
  }
  link_to("target", "nospace");
  check(points("nospace", "target"), "room again");
  remove("nospace");
}

int
main(void)
{
  struct {
    void (*run)(void);
    char *name;
  } tests[] = {
    {follow, "follow"},
    {relative_targets, "relative_targets"},
    {directory_links, "directory_links"},
    {chains, "chains"},
    {dangling, "dangling"},
    {nofollow, "nofollow"},
    {bad_arguments, "bad_arguments"},
    {removal, "removal"},
    {exec_through_link, "exec_through_link"},
    {contention, "contention"},
    {full_disk, "full_disk"},
  };

  check(mkdir("/slc") == 0 && chdir("/slc") == 0, "work directory");
  for (int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
    tests[i].run();
    printf("ok %s\n", tests[i].name);
  }
  check(chdir("/") == 0 && unlink("slc") == 0, "work directory left empty");
  printf("symlinkcheck: all passed\n");
  exit(0);
}
