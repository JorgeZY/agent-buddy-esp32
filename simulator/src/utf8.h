#ifndef AGENT_UTF8_H
#define AGENT_UTF8_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Invalid bytes consume one byte and produce U+FFFD. */
size_t agent_utf8_next(const char *text, uint32_t *codepoint);
bool agent_utf8_valid(const char *text);
void agent_utf8_copy(char *destination, size_t capacity, const char *source);
#endif
