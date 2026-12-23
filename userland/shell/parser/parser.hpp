// SPDX-License-Identifier: BSD-3-Clause
//
// Parse tree originally written by Maximilian Machedon

#pragma once

// a string literal made of parts. "name=value" is three parts: "name" "=" "value"
// if expand is true, string is the NAME of an environment variable (no '$')
// next_word links the words of a params / redirect list
typedef struct word_t {
    const char *string;
    bool expand;
    struct word_t *next_part;
    struct word_t *next_word;
} word_t;

#define IO_REGULAR      0x00
#define IO_OUT_APPEND   0x01
#define IO_ERR_APPEND   0x02

typedef struct {
    word_t *verb;
    word_t *params;
    word_t *in;
    word_t *out;
    word_t *err;
    int io_flags;
    struct command_t *up;
    void *aux;
} simple_command_t;

typedef enum {
    OP_NONE,
    OP_SEQUENTIAL,          // a ; b
    OP_PARALLEL,            // a & b
    OP_CONDITIONAL_ZERO,    // a && b
    OP_CONDITIONAL_NZERO,   // a || b
    OP_PIPE,                // a | b
    OP_DUMMY
} operator_t;

// if op == OP_NONE: scmd != NULL and cmd1 == cmd2 == NULL
// else:             scmd == NULL and cmd1, cmd2 != NULL
typedef struct command_t {
    struct command_t *up;
    struct command_t *cmd1;
    struct command_t *cmd2;
    operator_t op;
    simple_command_t *scmd;
    void *aux;
} command_t;

// called once when a line fails to parse
// where is the index of the offending character in the line
void parse_error(const char *str, const int where);

// parses a single line. it may end in "\r\n\0", "\n\0" or "\0"
// *root must be NULL when calling
//
// returns false on error (parse_error() was already called)
// returns true otherwise. *root stays NULL if the line was empty or only blanks
//
// the tree lives until the next parse_line() or free_parse_memory()
bool parse_line(const char *line, command_t **root);

// frees the tree. call it even if parse_line() failed
void free_parse_memory();
