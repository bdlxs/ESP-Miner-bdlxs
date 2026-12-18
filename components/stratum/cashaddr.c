#include "cashaddr.h"
#include <string.h>

static const char alphabet[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
enum { CHECKSUM_SIZE = 8, HASH160_PAYLOAD = 34, HASH256_PAYLOAD = 53 };

static uint64_t polymod_step(uint64_t checksum, unsigned value)
{
    static const uint64_t generator[] = {
        0x98f2bc8e61ULL, 0x79b76d99e2ULL, 0xf33e5fb3c4ULL, 0xae2eabe2a8ULL, 0x1e4f43e470ULL,
    };
    unsigned top = checksum >> 35;
    checksum = ((checksum & 0x07ffffffffULL) << 5) ^ value;
    for (unsigned i = 0; i < 5; i++) {
        if (top & (1u << i)) checksum ^= generator[i];
    }
    return checksum;
}

static uint64_t prefix_checksum(const char *prefix)
{
    uint64_t checksum = 1;
    for (; *prefix; prefix++) checksum = polymod_step(checksum, *prefix & 31);
    return polymod_step(checksum, 0);
}

bool cashaddr_encode(const char *prefix, bool script_hash, const uint8_t *hash, size_t hash_len,
                     char *output, size_t capacity)
{
    if (hash_len != 20 && !(script_hash && hash_len == 32)) return false;
    size_t prefix_len = strlen(prefix);
    size_t payload_len = ((1 + hash_len) * 8 + 4) / 5;
    if (capacity < prefix_len + 1 + payload_len + CHECKSUM_SIZE + 1) return false;

    uint8_t bytes[33] = {hash_len == 32 ? 11 : script_hash ? 8 : 0};
    memcpy(bytes + 1, hash, hash_len);
    memcpy(output, prefix, prefix_len);
    char *next = output + prefix_len;
    *next++ = ':';
    uint64_t checksum = prefix_checksum(prefix);
    uint32_t acc = 0;
    unsigned bits = 0;
    for (size_t i = 0; i <= hash_len; i++) {
        acc = (acc << 8) | bytes[i];
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            unsigned value = (acc >> bits) & 31;
            *next++ = alphabet[value];
            checksum = polymod_step(checksum, value);
        }
    }
    if (bits) {
        unsigned value = (acc << (5 - bits)) & 31;
        *next++ = alphabet[value];
        checksum = polymod_step(checksum, value);
    }
    for (unsigned i = 0; i < CHECKSUM_SIZE; i++) checksum = polymod_step(checksum, 0);
    checksum ^= 1;
    for (int i = CHECKSUM_SIZE - 1; i >= 0; i--) *next++ = alphabet[(checksum >> (5 * i)) & 31];
    *next = '\0';
    return true;
}

bool cashaddr_decode(const char *prefix, const char *address, bool extended,
                     bool *script_hash, uint8_t hash[32], size_t *hash_len)
{
    const char *separator = strchr(address, ':');
    const char *payload = separator ? separator + 1 : address;
    size_t length = strlen(payload);
    if ((length != HASH160_PAYLOAD + CHECKSUM_SIZE && (!extended || length != HASH256_PAYLOAD + CHECKSUM_SIZE)) ||
        (separator && (size_t)(separator - address) != strlen(prefix))) return false;

    bool lower = false, upper = false;
    uint64_t checksum = prefix_checksum(prefix);
    uint8_t bytes[33];
    size_t count = 0;
    uint32_t acc = 0;
    unsigned bits = 0;
    for (const char *p = address; *p; p++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') {
            upper = true;
            c += 'a' - 'A';
        } else if (c >= 'a' && c <= 'z') {
            lower = true;
        }
        if (p < payload) {
            if (p != separator && c != prefix[p - address]) return false;
            continue;
        }
        const char *digit = strchr(alphabet, c);
        if (!digit) return false;
        unsigned value = digit - alphabet;
        checksum = polymod_step(checksum, value);
        if ((size_t)(p - payload) < length - CHECKSUM_SIZE) {
            bits += 5;
            acc = (acc << 5) | value;
            if (bits >= 8) {
                bits -= 8;
                bytes[count++] = (uint8_t)(acc >> bits);
            }
        }
    }
    if ((count != 21 && count != 33) || (upper && lower) ||
        checksum != 1 || (acc & ((1u << bits) - 1))) return false;

    // Token-aware types (16 / 24 / 27) encode the same locking scripts.
    uint8_t version = bytes[0];
    if (extended && (version == 16 || version == 24 || version == 27)) version -= 16;
    if (count == 21 ? (version != 0 && version != 8) : version != 11) return false;
    *script_hash = version != 0;
    *hash_len = count - 1;
    memcpy(hash, bytes + 1, *hash_len);
    return true;
}
