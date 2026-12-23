#pragma once

// every builtin has the signature of a main(): argv[0] is the command name, argv is
// NULL terminated. returns 0 on success and non-zero on failure.
// they only use syscalls, never shell state, so once spawn + waitpid are implemented
// each one can become its own ELF by adding a main() that calls it
typedef int (*builtin_fn)(int argc, char *argv[]);

struct builtin {
    const char *name;
    builtin_fn fn;
    const char *help;
};

// terminated by an entry with name == nullptr
extern const struct builtin builtins[];

// returns nullptr if name is not a builtin
const struct builtin *find_builtin(const char *name);

// writes "cmd: msg: arg\n" (or "cmd: msg\n" if arg is nullptr) to stderr
void shell_error(const char *cmd, const char *msg, const char *arg);
