#include "utils.h"

#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdbool.h>

#include "bitcoin_hash.h"

#define HASH_CNT_LSB 0x100000000uLL // 2^32 hashes for difficulty 1

static const char hex_table[] = "0123456789abcdef";

static const uint8_t hex_val_table[256] = {
    ['0'] = 0, ['1'] = 1, ['2'] = 2, ['3'] = 3, ['4'] = 4,
    ['5'] = 5, ['6'] = 6, ['7'] = 7, ['8'] = 8, ['9'] = 9,
    ['a'] = 10, ['b'] = 11, ['c'] = 12, ['d'] = 13, ['e'] = 14, ['f'] = 15,
    ['A'] = 10, ['B'] = 11, ['C'] = 12, ['D'] = 13, ['E'] = 14, ['F'] = 15
};

size_t bin2hex(const uint8_t *buf, size_t buflen, char *hex, size_t hexlen)
{
    if (!hexlen || buflen > (hexlen - 1) / 2) {
        return 0;
    }

    for (size_t i = 0; i < buflen; i++) {
        hex[2 * i] = hex_table[buf[i] >> 4];
        hex[2 * i + 1] = hex_table[buf[i] & 0x0F];
    }
    hex[2 * buflen] = '\0';
    return 2 * buflen;
}

size_t hex2bin(const char *hex, uint8_t *bin, size_t bin_len)
{
    size_t len = 0;

    while (len < bin_len && hex[0]) {
        if (!hex[1]) {
            bin[len++] = hex_val_table[(unsigned char)hex[0]] << 4;
            break;
        }
        bin[len++] = (hex_val_table[(unsigned char)hex[0]] << 4) | hex_val_table[(unsigned char)hex[1]];
        hex += 2;
    }

    return len;
}

void print_hex(const uint8_t *b, size_t len,
               const size_t in_line, const char *prefix)
{
    size_t i = 0;
    const uint8_t *end = b + len;

    if (prefix == NULL)
    {
        prefix = "";
    }

    printf("%s", prefix);
    while (b < end)
    {
        if (++i > in_line)
        {
            printf("\n%s", prefix);
            i = 1;
        }
        printf("%02X ", (uint8_t)*b++);
    }
    printf("\n");
    fflush(stdout);
}

void double_sha256_bin(const uint8_t *data, const size_t data_len, uint8_t dest[32])
{
    uint8_t first_hash_output[32];

    sha256_digest(data, data_len, first_hash_output);
    sha256_digest(first_hash_output, 32, dest);
}

void midstate_sha256_bin(const uint8_t *data, const size_t data_len, uint8_t dest[32])
{
    (void)data_len; // A midstate always covers the first 64-byte header block.
    sha256_midstate(data, dest);
}

void reverse_32bit_words(const uint8_t src[32], uint8_t dest[32])
{
    // bm_job midstates follow a byte field and need not be word aligned.
    for (int i = 0; i < 8; i++) {
        memcpy(dest + i * 4, src + (7 - i) * 4, 4);
    }
}

void reverse_endianness_per_word(uint8_t data[32])
{
    for (size_t i = 0; i < 32; i += 4) {
        uint32_t word;
        memcpy(&word, data + i, sizeof(word));
        word = __builtin_bswap32(word);
        memcpy(data + i, &word, sizeof(word));
    }
}

// static const double truediffone = 26959535291011309493156476344723991336010898738574164086137773096960.0;
static const double bits192 = 6277101735386680763835789423207666416102355444464034512896.0;
static const double bits128 = 340282366920938463463374607431768211456.0;
static const double bits64 = 18446744073709551616.0;

/* Converts a little endian 256 bit value to a double */
double le256todouble(const void *target)
{
    uint64_t words[4];
    memcpy(words, target, sizeof(words));
    return words[3] * bits192 + words[2] * bits128 + words[1] * bits64 + words[0];
}

void prettyHex(unsigned char *buf, int len)
{
    int i;
    printf("[");
    for (i = 0; i < len - 1; i++)
    {
        printf("%02X ", buf[i]);
    }
    printf("%02X]", buf[len - 1]);
}

/* Calculate the network difficulty from nBits */
double networkDifficulty(uint32_t nBits)
{
    int size = nBits >> 24;
#ifdef STRATUM_ZIG_TARGET
    extern uint32_t compact_mantissa(uint32_t);
    uint32_t mantissa = compact_mantissa(nBits);
#else
    uint32_t mantissa = nBits & 0x007fffff;
    if ((nBits & 0x00800000) || size > 34 || (size > 33 && mantissa > 255) ||
        (size > 32 && mantissa > 65535)) return INFINITY;
    if (size < 3) mantissa >>= 8 * (3 - size);
#endif
    if (!mantissa) return INFINITY;
    return ldexp(65535.0 / mantissa, 208 - 8 * (size > 3 ? size - 3 : 0));
}

/* Convert a uint64_t value into a truncated string for displaying with its
 * associated suitable for Mega, Giga etc. Buf array needs to be long enough */
void suffixString(uint64_t val, char * buf, size_t bufsiz, int sigdigits)
{
    const double dkilo = 1000.0;
    const uint64_t kilo = 1000ull;
    const uint64_t mega = 1000000ull;
    const uint64_t giga = 1000000000ull;
    const uint64_t tera = 1000000000000ull;
    const uint64_t peta = 1000000000000000ull;
    const uint64_t exa = 1000000000000000000ull;
    char suffix[2] = "";
    bool decimal = true;
    double dval;

    if (val >= exa) {
        val /= peta;
        dval = (double) val / dkilo;
        strcpy(suffix, "E");
    } else if (val >= peta) {
        val /= tera;
        dval = (double) val / dkilo;
        strcpy(suffix, "P");
    } else if (val >= tera) {
        val /= giga;
        dval = (double) val / dkilo;
        strcpy(suffix, "T");
    } else if (val >= giga) {
        val /= mega;
        dval = (double) val / dkilo;
        strcpy(suffix, "G");
    } else if (val >= mega) {
        val /= kilo;
        dval = (double) val / dkilo;
        strcpy(suffix, "M");
    } else if (val >= kilo) {
        dval = (double) val / dkilo;
        strcpy(suffix, "k");
    } else {
        dval = val;
        decimal = false;
    }

    if (!sigdigits) {
        if (decimal)
            snprintf(buf, bufsiz, "%.2f%s", dval, suffix);
        else
            snprintf(buf, bufsiz, "%d%s", (unsigned int) dval, suffix);
    } else {
        /* Always show sigdigits + 1, padded on right with zeroes
         * followed by suffix */
        int ndigits = sigdigits - 1 - (dval > 0.0 ? floor(log10(dval)) : 0);

        snprintf(buf, bufsiz, "%*.*f%s", sigdigits + 1, ndigits, dval, suffix);
    }
}

float hashCounterToGhs(uint64_t duration_us, uint32_t counter)
{
    if (duration_us == 0) return 0.0f;
    float seconds = duration_us / 1000000.0;
    float hashrate = counter / seconds * (float)HASH_CNT_LSB; // Make sure it stays in float
    return hashrate / 1e9f; // Convert to Gh/s
}
