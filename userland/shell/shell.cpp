#include "parser.hpp"
#include "cmd.hpp"
#include "../userland.hpp"
#include "../libc/stdio.hpp"
#include "format.hpp"
#include "../libc/userland_heap.hpp"
#include "string.hpp"

#define PROMPT          "> "
#ifndef CHUNK_SIZE
#define CHUNK_SIZE      256
#endif
// MAX_FILE_FD in the kernel's process.hpp
#define MAX_FD          1024

extern "C" int main(void *arg);

[[noreturn]] static void die(const char *msg) {
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "shell: %s\n", msg);
    if (n > 0)
        sys_write(2, buf, n < static_cast<int>(sizeof(buf)) ? n : sizeof(buf) - 1);

    sys_exit();
    for (;;) {}
}

void parse_error(const char *str, const int where) {
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "Parse error near %d: %s\n", where, str);
    if (n > 0)
        sys_write(2, buf, n < static_cast<int>(sizeof(buf)) ? n : sizeof(buf) - 1);
}

static char *read_line(void)
{
    char *line = nullptr;
    size_t line_length = 0;

    char chunk[CHUNK_SIZE];

    for (;;) {
        // tty_read never returns more than one line per call, so a '\n' can only be the last
        // byte of a chunk. it returns what was typed so far when Ctrl-D is hit mid line, and
        // a line longer than the chunk comes back in several reads
        long n = sys_read(0, chunk, sizeof(chunk));
        if (n <= 0)
            break;

        size_t keep = n;
        bool endline = chunk[keep - 1] == '\n';
        if (endline) {
            keep--;
            if (keep > 0 && chunk[keep - 1] == '\r')
                keep--;
        }

        char *grown = static_cast<char *>(realloc(line, line_length + keep + 1));
        if (grown == nullptr) {
            free(line);
            die("Error allocating command line");
        }
        line = grown;

        memcpy(line + line_length, chunk, keep);
        line_length += keep;
        line[line_length] = '\0';

        if (endline)
            break;
    }

    return line;
}

static void start_shell(void)
{
    char *line;
    command_t *root;

    int ret;

    for (;;) {
        printf(PROMPT);
        ret = 0;

        root = nullptr;
        line = read_line();
        if (line == nullptr)
            return;
        parse_line(line, &root);

        if (root != nullptr)
            ret = parse_command(root, 0, nullptr);

        free_parse_memory();
        free(line);

        if (ret == SHELL_EXIT)
            break;
    }
}

int main(void *arg)
{
    // for (int i = 3; i < MAX_FD; i++)
    //     sys_close(i);

    start_shell();

    return 0;
}
