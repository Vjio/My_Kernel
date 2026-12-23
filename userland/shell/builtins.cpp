#include "builtins.hpp"
#include "../userland.hpp"
#include "../libc/stdio.hpp"
#include "format.hpp"
#include "string.hpp"

// same values as the kernel's syscall.hpp / syscall.cpp. userland.hpp doesn't have them yet,
// so this is probably the place to move them to
#ifndef O_RDONLY
#define O_RDONLY        0x00
#define O_WRONLY        0x01
#define O_CREAT         0x40
#define O_TRUNC         0x200
#endif
#ifndef AT_FDCWD
#define AT_FDCWD        (-100)
#define AT_REMOVEDIR    0x200
#endif

#define IO_BUF_SIZE     1024
// entries fetched per getdents call. struct dirent is 68 bytes and the stack is small
#define LS_BATCH        16
#define PATH_BUF_SIZE   256

// ---- helpers ---------------------------------------------------------------

void shell_error(const char *cmd, const char *msg, const char *arg) {
    char buf[PATH_BUF_SIZE];
    int n;

    if (arg != nullptr)
        n = snprintf(buf, sizeof(buf), "%s: %s: %s\n", cmd, msg, arg);
    else
        n = snprintf(buf, sizeof(buf), "%s: %s\n", cmd, msg);
    if (n < 0)
        return;

    // truncated. keep the newline
    if (static_cast<size_t>(n) >= sizeof(buf)) {
        n = sizeof(buf) - 1;
        buf[n - 1] = '\n';
    }

    sys_write(2, buf, n);
}

// the syscall wrappers take char * even though the kernel only reads the path
static int open_path(const char *path, int flags) {
    return sys_open(const_cast<char *>(path), flags);
}

// writes everything or fails
static bool write_all(int fd, const char *buf, size_t n) {
    while (n > 0) {
        long written = sys_write(fd, buf, n);
        if (written <= 0)
            return false;
        buf += written;
        n -= written;
    }
    return true;
}

// there is no stat() yet. getdents only works on directories, so it doubles as a type check.
// WARNING: on a directory this consumes one entry of fd's cursor, so only use it on an fd
// you are going to throw away
static bool fd_is_directory(int fd) {
    struct dirent probe;
    return sys_getdents(fd, &probe, 1) >= 0;
}

static bool path_is_directory(const char *path) {
    int fd = open_path(path, O_RDONLY);
    if (fd < 0)
        return false;

    bool dir = fd_is_directory(fd);
    sys_close(fd);
    return dir;
}

// copies fd to out until EOF. returns false on a read or write error
static bool copy_fd(int in, int out) {
    char buf[IO_BUF_SIZE];

    for (;;) {
        long n = sys_read(in, buf, sizeof(buf));
        if (n < 0)
            return false;
        if (n == 0)
            return true;
        if (!write_all(out, buf, n))
            return false;
    }
}

// ---- commands --------------------------------------------------------------

static int cmd_help(int, char *[]) {
    printf("commands:\n");
    for (const struct builtin *b = builtins; b->name != nullptr; b++)
        printf("  %s - %s\n", b->name, b->help);
    printf("  exit - leave the shell (quit works too)\n");
    printf("operators: ;  &&  ||\n");
    return 0;
}

static int cmd_echo(int argc, char *argv[]) {
    int i = 1;
    bool newline = true;

    if (i < argc && strcmp(argv[i], "-n") == 0) {
        newline = false;
        i++;
    }

    for (; i < argc; i++) {
        printf("%s", argv[i]);
        if (i + 1 < argc)
            putchar(' ');
    }

    if (newline)
        putchar('\n');
    return 0;
}

// lists one directory. a plain file is just printed back, like the real ls does
static int ls_one(const char *path, bool all) {
    int fd = open_path(path, O_RDONLY);
    if (fd < 0) {
        shell_error("ls", "cannot access", path);
        return 1;
    }

    struct dirent entries[LS_BATCH];
    bool first = true;
    int n;

    while ((n = sys_getdents(fd, entries, LS_BATCH)) > 0) {
        first = false;

        for (int i = 0; i < n; i++) {
            const char *name = entries[i].name;
            bool dots = strcmp(name, ".") == 0 || strcmp(name, "..") == 0;

            if (dots && !all)
                continue;

            printf("%s", name);

            // mark directories with a trailing slash
            if (!dots) {
                char child[PATH_BUF_SIZE];
                int len = snprintf(child, sizeof(child), "%s/%s", path, name);
                if (len > 0 && static_cast<size_t>(len) < sizeof(child) && path_is_directory(child))
                    putchar('/');
            }
            putchar('\n');
        }
    }

    sys_close(fd);

    if (n < 0) {
        // getdents fails on the very first call for anything that is not a directory
        if (first) {
            printf("%s\n", path);
            return 0;
        }
        shell_error("ls", "read error", path);
        return 1;
    }

    return 0;
}

static int cmd_ls(int argc, char *argv[]) {
    bool all = false;
    int i = 1;

    for (; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++) {
        for (const char *c = argv[i] + 1; *c != '\0'; c++) {
            if (*c != 'a') {
                char opt[2] = { *c, '\0' };
                shell_error("ls", "invalid option", opt);
                return 1;
            }
            all = true;
        }
    }

    // no paths means the current directory
    if (i == argc)
        return ls_one(".", all);

    int status = 0;
    bool header = (argc - i) > 1;

    for (bool first = true; i < argc; i++, first = false) {
        if (header) {
            if (!first)
                putchar('\n');
            printf("%s:\n", argv[i]);
        }
        status |= ls_one(argv[i], all);
    }

    return status;
}

static int cmd_cat(int argc, char *argv[]) {
    // no arguments: copy the terminal until Ctrl-D
    if (argc == 1)
        return copy_fd(0, 1) ? 0 : 1;

    int status = 0;

    for (int i = 1; i < argc; i++) {
        int fd = open_path(argv[i], O_RDONLY);
        if (fd < 0) {
            shell_error("cat", "cannot open", argv[i]);
            status = 1;
            continue;
        }

        // reading a directory would hand back the raw entry table
        if (fd_is_directory(fd)) {
            shell_error("cat", "is a directory", argv[i]);
            status = 1;
        } else if (!copy_fd(fd, 1)) {
            shell_error("cat", "read error", argv[i]);
            status = 1;
        }

        sys_close(fd);
    }

    return status;
}

static int cmd_cp(int argc, char *argv[]) {
    if (argc != 3) {
        shell_error("cp", "usage: cp <source> <destination>", nullptr);
        return 1;
    }

    // there is no stat() to compare inodes with, so this only catches the obvious case.
    // opening the destination with O_TRUNC would wipe the source
    if (strcmp(argv[1], argv[2]) == 0) {
        shell_error("cp", "source and destination are the same", argv[1]);
        return 1;
    }

    int in = open_path(argv[1], O_RDONLY);
    if (in < 0) {
        shell_error("cp", "cannot open", argv[1]);
        return 1;
    }

    if (fd_is_directory(in)) {
        shell_error("cp", "is a directory", argv[1]);
        sys_close(in);
        return 1;
    }

    int out = open_path(argv[2], O_WRONLY | O_CREAT | O_TRUNC);
    if (out < 0) {
        shell_error("cp", "cannot create", argv[2]);
        sys_close(in);
        return 1;
    }

    int status = 0;
    if (!copy_fd(in, out)) {
        shell_error("cp", "copy failed", argv[2]);
        status = 1;
    }

    sys_close(in);
    sys_close(out);
    return status;
}

static int cmd_mv(int argc, char *argv[]) {
    if (argc != 3) {
        shell_error("mv", "usage: mv <source> <destination>", nullptr);
        return 1;
    }

    if (sys_renameat(AT_FDCWD, argv[1], AT_FDCWD, argv[2]) != 0) {
        shell_error("mv", "cannot move", argv[1]);
        return 1;
    }
    return 0;
}

static int cmd_ln(int argc, char *argv[]) {
    if (argc != 3) {
        shell_error("ln", "usage: ln <existing> <new name>  (hard link)", nullptr);
        return 1;
    }

    if (sys_linkat(AT_FDCWD, argv[1], AT_FDCWD, argv[2], 0) != 0) {
        shell_error("ln", "cannot link", argv[1]);
        return 1;
    }
    return 0;
}

// one syscall over every argument. keeps going after a failure, like the real tools
static int for_each_arg(int argc, char *argv[], int (*op)(char *path), const char *cmd,
                        const char *failure) {
    if (argc < 2) {
        shell_error(cmd, "missing operand", nullptr);
        return 1;
    }

    int status = 0;
    for (int i = 1; i < argc; i++) {
        if (op(argv[i]) != 0) {
            shell_error(cmd, failure, argv[i]);
            status = 1;
        }
    }
    return status;
}

static int do_mkdir(char *path)  { return sys_mkdir(path); }
static int do_rmdir(char *path)  { return sys_unlinkat(AT_FDCWD, path, AT_REMOVEDIR); }
static int do_rm(char *path)     { return sys_unlinkat(AT_FDCWD, path, 0); }

// creates the file if it doesn't exist. never truncates. there are no timestamps to update
static int do_touch(char *path) {
    int fd = sys_open(path, O_WRONLY | O_CREAT);
    if (fd < 0)
        return -1;
    sys_close(fd);
    return 0;
}

static int cmd_mkdir(int argc, char *argv[]) {
    return for_each_arg(argc, argv, do_mkdir, "mkdir", "cannot create directory");
}

static int cmd_rmdir(int argc, char *argv[]) {
    return for_each_arg(argc, argv, do_rmdir, "rmdir", "cannot remove (not an empty directory?)");
}

static int cmd_rm(int argc, char *argv[]) {
    return for_each_arg(argc, argv, do_rm, "rm", "cannot remove (use rmdir for directories)");
}

static int cmd_touch(int argc, char *argv[]) {
    return for_each_arg(argc, argv, do_touch, "touch", "cannot create");
}

// these two need syscalls that don't exist yet (chdir, getcwd). they are here so that the
// dispatcher has something to call once they do
static int cmd_cd(int, char *[]) {
    shell_error("cd", "not supported yet (needs a chdir syscall)", nullptr);
    return 1;
}

static int cmd_pwd(int, char *[]) {
    shell_error("pwd", "not supported yet (needs a getcwd syscall)", nullptr);
    return 1;
}

// ---- table -----------------------------------------------------------------

const struct builtin builtins[] = {
    { "help",   cmd_help,   "list the commands" },
    { "echo",   cmd_echo,   "echo [-n] <text>..." },
    { "ls",     cmd_ls,     "ls [-a] [path]..." },
    { "cat",    cmd_cat,    "cat [file]...   (no file: read the terminal)" },
    { "cp",     cmd_cp,     "cp <source> <destination>" },
    { "mv",     cmd_mv,     "mv <source> <destination>" },
    { "rm",     cmd_rm,     "rm <file>..." },
    { "mkdir",  cmd_mkdir,  "mkdir <dir>..." },
    { "rmdir",  cmd_rmdir,  "rmdir <dir>...   (empty directories only)" },
    { "touch",  cmd_touch,  "touch <file>...  (creates empty files)" },
    { "ln",     cmd_ln,     "ln <existing> <new name>   (hard link)" },
    { "cd",     cmd_cd,     "not supported yet" },
    { "pwd",    cmd_pwd,    "not supported yet" },
    { nullptr,  nullptr,    nullptr }
};

const struct builtin *find_builtin(const char *name) {
    for (const struct builtin *b = builtins; b->name != nullptr; b++)
        if (strcmp(b->name, name) == 0)
            return b;
    return nullptr;
}
