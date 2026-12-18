#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Tokenizes a writable list. A zero mask selects all columns.
uint32_t statistics_columns(char *columns);
typedef bool (*statistics_sink)(void *ctx, const char *data, size_t length);
bool statistics_json(char *buf, size_t capacity, uint32_t mask, uint64_t now,
                     statistics_sink send, void *ctx);
