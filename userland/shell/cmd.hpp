#pragma once
#include "parser.hpp"

// returned by parse_command() when the shell should quit
#define SHELL_EXIT  -100

// executes a parsed command tree
// returns the exit status of the last command that ran (0 means success)
// returns SHELL_EXIT if exit / quit was run
//
// father and level are currently unused, they would need to be used
// for pipes or parallel commands. there are not yet implemented
int parse_command(command_t *c, int level, command_t *father);
