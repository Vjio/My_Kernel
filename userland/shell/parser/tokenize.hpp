#pragma once

// splits line IN PLACE into whitespace separated arguments.
//
// - 'single' and "double" quotes group characters (spaces included) into one argument.
//   the quotes themselves are removed. there are no escapes and no $VAR expansion
// - an empty pair of quotes ("") produces an empty argument
// - every argument is a pointer into line, which gets modified
// - argv is NULL terminated, so it must have room for max_args + 1 pointers
//
// returns argc
// returns -1 if a quote is never closed or there are more than max_args arguments
int tokenize(char *line, char *argv[], int max_args);
