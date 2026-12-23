// SPDX-License-Identifier: BSD-3-Clause
//
// grammar (lowest to highest precedence, all left associative)
//
//   line       := command [END]
//   command    := command ';'  command
//               | command '&'  command
//               | command '&&' command | command '||' command
//               | command '|'  command
//               | simple
//   simple     := word { word | redirect }
//   redirect   := ('>' | '>>' | '2>' | '2>>' | '&>' | '<') word
//   word       := one or more parts with no blank between them
//   part       := bare text | $NAME | 'literal' | "text with $NAME"
//

#include "parser.hpp"
#include "../../libc/userland_heap.hpp"
#include "memory.hpp"
#include "string.hpp"

// ---- memory ----------------------------------------------------------------
// everything a parse allocates goes into one list, so free_parse_memory() can
// release it no matter where the parse stopped

struct alloc_header {
    alloc_header *next;
};

static alloc_header *g_allocs = nullptr;

// zeroed. returns nullptr if out of memory
static void *parse_alloc(size_t size) {
    alloc_header *h = static_cast<alloc_header *>(malloc(sizeof(alloc_header) + size));
    if (h == nullptr)
        return nullptr;

    h->next = g_allocs;
    g_allocs = h;

    void *payload = h + 1;
    memset(payload, 0, size);
    return payload;
}

static char *parse_strndup(const char *s, size_t n) {
    char *d = static_cast<char *>(parse_alloc(n + 1));
    if (d != nullptr)
        memcpy(d, s, n);
    return d;
}

void free_parse_memory() {
    while (g_allocs != nullptr) {
        alloc_header *next = g_allocs->next;
        free(g_allocs);
        g_allocs = next;
    }
}

// ---- tokens ----------------------------------------------------------------

enum tok_type {
    T_END,
    T_PART,
    T_SEQ,          // ;
    T_PAR,          // &
    T_AND,          // &&
    T_OR,           // ||
    T_PIPE,         // |
    T_OUT,          // >
    T_ERR,          // 2>
    T_OUT_ERR,      // &>
    T_APPEND_OUT,   // >>
    T_APPEND_ERR,   // 2>>
    T_IN            // <
};

struct token {
    tok_type type;
    // T_PART only. text is the variable name (without '$') if expand is true
    const char *text;
    bool expand;
    // blank(s) came right before this token. parts without one are glued into the same word
    bool space_before;
    size_t pos;
};

struct parser {
    const char *line;
    struct token *toks;
    size_t cap;
    size_t count;
    size_t cur;
    bool failed;
};

static bool fail(struct parser *p, const char *msg, size_t where) {
    if (!p->failed) {
        p->failed = true;
        parse_error(msg, static_cast<int>(where));
    }
    return false;
}

static bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

// letters, digits and - \ + : . _ % ? * ~ / ,   (parameterValue in parser.l)
static bool is_word_char(char c) {
    if (is_letter(c) || is_digit(c))
        return true;
    switch (c) {
    case '-': case '\\': case '+': case ':': case '.':
    case '_': case '%': case '?': case '*': case '~':
    case '/': case ',':
        return true;
    default:
        return false;
    }
}

// length of the variable name at s: (_|letter)(_|letter|digit)*
// 0 if there is none
static size_t env_name_len(const char *s) {
    if (!(s[0] == '_' || is_letter(s[0])))
        return 0;

    size_t n = 1;
    while (s[n] == '_' || is_letter(s[n]) || is_digit(s[n]))
        n++;
    return n;
}

static bool push_op(struct parser *p, tok_type type, size_t pos, bool space) {
    if (p->count == p->cap)
        return fail(p, "line too complex", pos);

    struct token *t = &p->toks[p->count++];
    t->type = type;
    t->text = nullptr;
    t->expand = false;
    t->space_before = space;
    t->pos = pos;
    return true;
}

static bool push_part(struct parser *p, const char *text, size_t len, bool expand,
                      size_t pos, bool space) {
    char *copy = parse_strndup(text, len);
    if (copy == nullptr)
        return fail(p, "out of memory", pos);

    if (!push_op(p, T_PART, pos, space))
        return false;

    struct token *t = &p->toks[p->count - 1];
    t->text = copy;
    t->expand = expand;
    return true;
}

// 'text'. everything up to the next quote is literal
static bool lex_single(struct parser *p, size_t *i, bool space) {
    const char *s = p->line;
    size_t open = *i;

    size_t n = 0;
    while (s[open + 1 + n] != '\0' && s[open + 1 + n] != '\'')
        n++;
    if (s[open + 1 + n] == '\0')
        return fail(p, "unterminated quote", open);

    if (!push_part(p, s + open + 1, n, false, open, space))
        return false;

    *i = open + n + 2;
    return true;
}

// "text $NAME text". like single quotes, but $NAME still expands
static bool lex_double(struct parser *p, size_t *i, bool space) {
    const char *s = p->line;
    size_t open = *i;
    size_t k = open + 1;
    bool any = false;

    for (;;) {
        if (s[k] == '\0')
            return fail(p, "unterminated quote", open);
        if (s[k] == '"')
            break;

        if (s[k] == '$') {
            size_t n = env_name_len(s + k + 1);
            if (n == 0)
                return fail(p, "invalid environment variable", k);
            if (!push_part(p, s + k + 1, n, true, k, space && !any))
                return false;
            k += n + 1;
        } else {
            size_t n = 0;
            while (s[k + n] != '\0' && s[k + n] != '"' && s[k + n] != '$')
                n++;
            if (!push_part(p, s + k, n, false, k, space && !any))
                return false;
            k += n;
        }
        any = true;
    }

    if (!any && !push_part(p, "", 0, false, open, space))
        return false;

    *i = k + 1;
    return true;
}

static bool lex(struct parser *p) {
    const char *s = p->line;
    size_t i = 0;
    bool space = false;

    for (;;) {
        char c = s[i];

        if (c == '\0')
            return push_op(p, T_END, i, space);

        if (c == ' ' || c == '\t') {
            space = true;
            i++;
            continue;
        }

        // the line may end in a newline, but nothing may come after it
        if (c == '\n' || (c == '\r' && s[i + 1] == '\n')) {
            size_t after = i + (c == '\r' ? 2 : 1);
            if (s[after] != '\0')
                return fail(p, "unexpected characters after end of line", i);
            return push_op(p, T_END, i, space);
        }

        // operators, longest match first
        tok_type op = T_END;
        size_t len = 0;
        switch (c) {
        case ';':
            op = T_SEQ; len = 1;
            break;
        case '|':
            if (s[i + 1] == '|') { op = T_OR; len = 2; }
            else                 { op = T_PIPE; len = 1; }
            break;
        case '&':
            if (s[i + 1] == '&')      { op = T_AND; len = 2; }
            else if (s[i + 1] == '>') { op = T_OUT_ERR; len = 2; }
            else                      { op = T_PAR; len = 1; }
            break;
        case '>':
            if (s[i + 1] == '>') { op = T_APPEND_OUT; len = 2; }
            else                 { op = T_OUT; len = 1; }
            break;
        case '<':
            op = T_IN; len = 1;
            break;
        case '2':
            // only at the start of a token: "file2>x" is read as the word "file2" first
            if (s[i + 1] == '>') {
                if (s[i + 2] == '>') { op = T_APPEND_ERR; len = 3; }
                else                 { op = T_ERR; len = 2; }
            }
            break;
        default:
            break;
        }

        if (len != 0) {
            if (!push_op(p, op, i, space))
                return false;
            i += len;
            space = false;
            continue;
        }

        if (c == '=') {
            // '=' is always a part of its own, which makes VAR=value easy to spot
            if (!push_part(p, s + i, 1, false, i, space))
                return false;
            i++;
        } else if (c == '$') {
            size_t n = env_name_len(s + i + 1);
            if (n == 0)
                return fail(p, "invalid environment variable", i);
            if (!push_part(p, s + i + 1, n, true, i, space))
                return false;
            i += n + 1;
        } else if (c == '\'') {
            if (!lex_single(p, &i, space))
                return false;
        } else if (c == '"') {
            if (!lex_double(p, &i, space))
                return false;
        } else if (is_word_char(c)) {
            size_t n = 0;
            while (is_word_char(s[i + n]))
                n++;
            if (!push_part(p, s + i, n, false, i, space))
                return false;
            i += n;
        } else {
            return fail(p, "unexpected character", i);
        }

        space = false;
    }
}

// ---- parse tree builders ---------------------------------------------------

static word_t *new_word(struct parser *p, const struct token *t) {
    word_t *w = static_cast<word_t *>(parse_alloc(sizeof(word_t)));
    if (w == nullptr) {
        fail(p, "out of memory", t->pos);
        return nullptr;
    }

    w->string = t->text;
    w->expand = t->expand;
    return w;
}

// appends w to the end of the next_word list. returns the head of the list
static word_t *add_word_to_list(word_t *w, word_t *list) {
    if (list == nullptr)
        return w;

    word_t *last = list;
    while (last->next_word != nullptr)
        last = last->next_word;
    last->next_word = w;
    return list;
}

// copies the parts of w (the strings are shared). the copy has no next_word
static word_t *copy_word(struct parser *p, const word_t *w) {
    word_t *head = nullptr;
    word_t *tail = nullptr;

    for (; w != nullptr; w = w->next_part) {
        word_t *c = static_cast<word_t *>(parse_alloc(sizeof(word_t)));
        if (c == nullptr) {
            fail(p, "out of memory", 0);
            return nullptr;
        }

        c->string = w->string;
        c->expand = w->expand;
        if (tail != nullptr)
            tail->next_part = c;
        else
            head = c;
        tail = c;
    }

    return head;
}

static command_t *new_command(struct parser *p, simple_command_t *scmd) {
    command_t *c = static_cast<command_t *>(parse_alloc(sizeof(command_t)));
    if (c == nullptr) {
        fail(p, "out of memory", 0);
        return nullptr;
    }

    c->op = OP_NONE;
    c->scmd = scmd;
    scmd->up = c;
    return c;
}

static command_t *bind_commands(struct parser *p, command_t *cmd1, command_t *cmd2,
                                operator_t op) {
    command_t *c = static_cast<command_t *>(parse_alloc(sizeof(command_t)));
    if (c == nullptr) {
        fail(p, "out of memory", 0);
        return nullptr;
    }

    c->op = op;
    c->cmd1 = cmd1;
    c->cmd2 = cmd2;
    cmd1->up = c;
    cmd2->up = c;
    return c;
}

// ---- parser ----------------------------------------------------------------

static const struct token *peek(struct parser *p) {
    return &p->toks[p->cur];
}

static void advance(struct parser *p) {
    // T_END is always the last token. never walk past it
    if (p->toks[p->cur].type != T_END)
        p->cur++;
}

// parts with no blank between them make one word
static word_t *parse_word(struct parser *p) {
    const struct token *t = peek(p);
    if (t->type != T_PART) {
        fail(p, "syntax error", t->pos);
        return nullptr;
    }

    word_t *head = new_word(p, t);
    if (head == nullptr)
        return nullptr;
    advance(p);

    word_t *tail = head;
    for (t = peek(p); t->type == T_PART && !t->space_before; t = peek(p)) {
        word_t *part = new_word(p, t);
        if (part == nullptr)
            return nullptr;

        tail->next_part = part;
        tail = part;
        advance(p);
    }

    return head;
}

static bool is_redirect(tok_type t) {
    switch (t) {
    case T_OUT: case T_ERR: case T_OUT_ERR:
    case T_APPEND_OUT: case T_APPEND_ERR: case T_IN:
        return true;
    default:
        return false;
    }
}

static command_t *parse_simple(struct parser *p) {
    word_t *verb = parse_word(p);
    if (verb == nullptr)
        return nullptr;

    simple_command_t *s = static_cast<simple_command_t *>(parse_alloc(sizeof(simple_command_t)));
    if (s == nullptr) {
        fail(p, "out of memory", 0);
        return nullptr;
    }
    s->verb = verb;
    s->io_flags = IO_REGULAR;

    for (;;) {
        const struct token *t = peek(p);

        if (t->type == T_PART) {
            word_t *w = parse_word(p);
            if (w == nullptr)
                return nullptr;
            s->params = add_word_to_list(w, s->params);
            continue;
        }

        if (!is_redirect(t->type))
            break;

        tok_type op = t->type;
        advance(p);

        // the target is mandatory: "ls >" is an error
        word_t *w = parse_word(p);
        if (w == nullptr)
            return nullptr;

        switch (op) {
        case T_OUT:
            s->out = add_word_to_list(w, s->out);
            break;
        case T_APPEND_OUT:
            s->out = add_word_to_list(w, s->out);
            s->io_flags |= IO_OUT_APPEND;
            break;
        case T_ERR:
            s->err = add_word_to_list(w, s->err);
            break;
        case T_APPEND_ERR:
            s->err = add_word_to_list(w, s->err);
            s->io_flags |= IO_ERR_APPEND;
            break;
        case T_OUT_ERR: {
            word_t *dup = copy_word(p, w);
            if (dup == nullptr)
                return nullptr;
            s->out = add_word_to_list(w, s->out);
            s->err = add_word_to_list(dup, s->err);
            break;
        }
        case T_IN:
            s->in = add_word_to_list(w, s->in);
            break;
        default:
            break;
        }
    }

    return new_command(p, s);
}

// -1 if t is not a binary operator
static int precedence(tok_type t) {
    switch (t) {
    case T_SEQ:             return 0;
    case T_PAR:             return 1;
    case T_AND: case T_OR:  return 2;
    case T_PIPE:            return 3;
    default:                return -1;
    }
}

static operator_t to_operator(tok_type t) {
    switch (t) {
    case T_SEQ:     return OP_SEQUENTIAL;
    case T_PAR:     return OP_PARALLEL;
    case T_AND:     return OP_CONDITIONAL_ZERO;
    case T_OR:      return OP_CONDITIONAL_NZERO;
    default:        return OP_PIPE;
    }
}

// precedence climbing. parses operators whose precedence is at least min_prec
static command_t *parse_command(struct parser *p, int min_prec) {
    command_t *lhs = parse_simple(p);
    if (lhs == nullptr)
        return nullptr;

    for (;;) {
        tok_type t = peek(p)->type;
        int prec = precedence(t);
        if (prec < min_prec)
            break;
        advance(p);

        // prec + 1 makes every operator left associative: a ; b ; c is (a ; b) ; c
        command_t *rhs = parse_command(p, prec + 1);
        if (rhs == nullptr)
            return nullptr;

        lhs = bind_commands(p, lhs, rhs, to_operator(t));
        if (lhs == nullptr)
            return nullptr;
    }

    return lhs;
}

bool parse_line(const char *line, command_t **root) {
    if (root == nullptr || *root != nullptr || line == nullptr)
        return false;

    free_parse_memory();

    struct parser p = {};
    p.line = line;

    // every token eats at least one character, plus the T_END at the end
    p.cap = strlen(line) + 2;
    p.toks = static_cast<struct token *>(parse_alloc(p.cap * sizeof(struct token)));
    if (p.toks == nullptr)
        return fail(&p, "out of memory", 0);

    if (!lex(&p))
        return false;

    // empty line or only blanks
    if (p.toks[0].type == T_END) {
        *root = nullptr;
        return true;
    }

    command_t *cmd = parse_command(&p, 0);
    if (cmd == nullptr)
        return false;

    if (peek(&p)->type != T_END)
        return fail(&p, "syntax error", peek(&p)->pos);

    *root = cmd;
    return true;
}
