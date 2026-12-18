#ifndef CASHADDR_H
#define CASHADDR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Mainnet P2PKH, P2SH20 and, on chains that support them, P2SH32 and CashTokens. */
bool cashaddr_encode(const char *prefix, bool script_hash, const uint8_t *hash, size_t hash_len,
                     char *output, size_t capacity);
bool cashaddr_decode(const char *prefix, const char *address, bool extended,
                     bool *script_hash, uint8_t hash[32], size_t *hash_len);

#endif
