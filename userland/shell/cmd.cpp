// executes the tree that parser.cpp builds. same structure as mini_shell's cmd.c, minus
// everything that needs kernel support that doesn't exist yet:
//
//   works now:   simple commands that are builtins, and the operators  ;  &&  ||
//   not yet:     > >> < 2> &>   (needs dup2 and stdin/stdout/stderr as real files)
//                |              (needs pipe)
//                &              (needs waitpid; spawn exists but nothing can wait on it)
//                external ELFs  (needs waitpid, to get the exit status back)
//                cd, pwd        (need chdir / getcwd)
//                VAR=x, $VAR    (need an environment)
//
// everything that isn't supported fails loudly instead of being silently ignored

#include "cmd.hpp"
#include "builtins.hpp"
#include "../libc/stdio.hpp"
#include "../libc/userland_heap.hpp"
#include "string.hpp"

// ---- words -----------------------------------------------------------------

// there is no environment yet, so every variable is unset (cmd.c's getenv() returning NULL)
static const char *shell_getenv(const char *name) {
    (void)name;
    return nullptr;
}

// concatenates the parts of a word, expanding the variables. free() the result
static char *get_word(const word_t *s) {
    size_t total = 0;
    for (const word_t *part = s; part != nullptr; part = part->next_part) {
        const char *text = part->expand ? shell_getenv(part->string) : part->string;
        if (text != nullptr)
            total += strlen(text);
    }

    char *result = static_cast<char *>(malloc(total + 1));
    if (result == nullptr)
        return nullptr;

    size_t pos = 0;
    for (const word_t *part = s; part != nullptr; part = part->next_part) {
        const char *text = part->expand ? shell_getenv(part->string) : part->string;
        if (text == nullptr)
            continue;

        size_t len = strlen(text);
        memcpy(result + pos, text, len);
        pos += len;
    }
    result[pos] = '\0';

    return result;
}

static void free_argv(char **argv, int argc) {
    if (argv == nullptr)
        return;

    for (int i = 0; i < argc; i++)
        free(argv[i]);
    free(argv);
}

// argv[0] is the verb, then the params. NULL terminated. free it with free_argv()
// returns nullptr if out of memory
static char **get_argv(const simple_command_t *command, int *size) {
    int argc = 1;
    for (const word_t *param = command->params; param != nullptr; param = param->next_word)
        argc++;

    char **argv = static_cast<char **>(malloc((argc + 1) * sizeof(char *)));
    if (argv == nullptr)
        return nullptr;

    int i = 0;
    const word_t *word = command->verb;
    while (i < argc) {
        argv[i] = get_word(word);
        if (argv[i] == nullptr) {
            free_argv(argv, i);
            return nullptr;
        }

        i++;
        word = (i == 1) ? command->params : word->next_word;
    }
    argv[argc] = nullptr;

    *size = argc;
    return argv;
}

// ---- execution -------------------------------------------------------------

// runs a simple command: exit, a builtin, or an error
static int parse_simple(simple_command_t *s, int level, command_t *father) {
    (void)level;
    (void)father;

    if (s == nullptr)
        return SHELL_EXIT;

    // refuse these instead of running the command with the wrong stdin/stdout
    if (s->in != nullptr || s->out != nullptr || s->err != nullptr) {
        shell_error("shell", "redirection is not supported yet", nullptr);
        return 1;
    }

    // VAR=value. the parser guarantees that the '=' is a part of its own
    if (s->verb->next_part != nullptr && strcmp(s->verb->next_part->string, "=") == 0) {
        shell_error("shell", "variables are not supported yet", nullptr);
        return 1;
    }

    int argc = 0;
    char **argv = get_argv(s, &argc);
    if (argv == nullptr) {
        shell_error("shell", "out of memory", nullptr);
        return 1;
    }

    const char *command = argv[0];
    int ret;

    if (strcmp(command, "exit") == 0 || strcmp(command, "quit") == 0) {
        ret = SHELL_EXIT;
    } else {
        const struct builtin *b = find_builtin(command);
        if (b != nullptr) {
            ret = b->fn(argc, argv);
        } else {
            // TODO: spawn() it once waitpid exists
            shell_error(command, "command not found", nullptr);
            ret = 127;
        }
    }

    free_argv(argv, argc);
    return ret;
}

int parse_command(command_t *c, int level, command_t *father) {
    if (c == nullptr || level < 0)
        return SHELL_EXIT;

    int ret = -1;

    // only one command, no operator
    if (c->op == OP_NONE)
        return parse_simple(c->scmd, level, father);

    switch (c->op) {
    case OP_SEQUENTIAL:
        /* Execute the commands one after the other. */
        ret = parse_command(c->cmd1, level + 1, c);
        if (ret == SHELL_EXIT)
            return ret;

        ret = parse_command(c->cmd2, level + 1, c);
        break;

    case OP_CONDITIONAL_NZERO:
        /* Execute the second command only if the first one returns non zero. */
        ret = parse_command(c->cmd1, level + 1, c);
        if (ret == SHELL_EXIT)
            return ret;

        if (ret != 0)
            ret = parse_command(c->cmd2, level + 1, c);
        break;

    case OP_CONDITIONAL_ZERO:
        /* Execute the second command only if the first one returns zero. */
        ret = parse_command(c->cmd1, level + 1, c);
        if (ret == SHELL_EXIT)
            return ret;

        if (ret == 0)
            ret = parse_command(c->cmd2, level + 1, c);
        break;

    case OP_PARALLEL:
        shell_error("shell", "'&' is not supported yet (needs waitpid)", nullptr);
        return 1;

    case OP_PIPE:
        shell_error("shell", "'|' is not supported yet (needs pipe)", nullptr);
        return 1;

    default:
        return SHELL_EXIT;
    }

    return ret;
}
