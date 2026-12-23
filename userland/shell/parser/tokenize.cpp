#include "tokenize.hpp"

static bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

int tokenize(char *line, char *argv[], int max_args) {
    int argc = 0;
    // the write pointer never gets ahead of the read pointer (quotes only remove characters),
    // so words can be compacted in place
    char *r = line;
    char *w = line;

    for (;;) {
        while (is_space(*r))
            r++;
        if (*r == '\0')
            break;

        if (argc == max_args)
            return -1;
        argv[argc++] = w;

        char quote = 0;
        while (*r != '\0') {
            if (quote) {
                if (*r == quote) {
                    quote = 0;
                    r++;
                } else {
                    *w++ = *r++;
                }
            } else if (*r == '\'' || *r == '"') {
                quote = *r++;
            } else if (is_space(*r)) {
                break;
            } else {
                *w++ = *r++;
            }
        }

        if (quote != 0)
            return -1;

        // r is on the delimiter (or the end of the string). skip it before
        // terminating the word, so that the NUL can never overwrite unread input
        if (*r != '\0')
            r++;
        *w++ = '\0';
    }

    argv[argc] = nullptr;
    return argc;
}
