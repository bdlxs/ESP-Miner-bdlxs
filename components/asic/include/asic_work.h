#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ASIC_NONCE_SPACE 4294967296.0
#define ASIC_BIP320_MASK 0x1fffe000u

static inline uint32_t asic_pow2_up(uint32_t n)
{
    uint32_t p = 1;
    while (p < n) p <<= 1;
    return p;
}

// Register 0x10 (hash counting number): how far each core sweeps its nonce slice
// per version batch. A fixed small value (0x1EB5) makes a chip with a narrow version
// mask sweep the same window again and report the same nonces. Formula of upstream
// BM1370_set_nonce_space(), minus twice the 134-cycle errata to avoid duplicates.
static inline uint32_t asic_hash_counting_number(double frequency_mhz, uint32_t asic_count, uint32_t cores)
{
    if (!(frequency_mhz > 0) || asic_count == 0 || cores == 0) return 0;
    const double space = ASIC_NONCE_SPACE / asic_pow2_up(cores) / asic_pow2_up(asic_count);
    const double hcn = space * 25.0 / frequency_mhz * 0.5 - 2 * 134;
    return hcn > 0 ? (uint32_t)hcn : 0;
}

// Time for the chain to sweep the nonce x version space of one job, 95 % of it:
// the next job must arrive before the chip runs out of work (upstream
// calculate_bm_timeout_ms). A full mask gives minutes, 3 bits about 53 ms.
static inline double asic_job_timeout_ms(double frequency_mhz, uint32_t asic_count, uint32_t small_cores,
                                         uint32_t cores, uint32_t version_mask)
{
    if (!(frequency_mhz > 0) || asic_count == 0 || cores == 0 || small_cores < cores) return 0;
    const double versions = (double)(1u << __builtin_popcount(version_mask & ASIC_BIP320_MASK));
    const double midstates = (double)asic_pow2_up(small_cores) / asic_pow2_up(cores);
    double serial_versions = versions / midstates;
    if (serial_versions < 1) serial_versions = 1;
    const double serial_nonces = ASIC_NONCE_SPACE / asic_pow2_up(cores) / asic_pow2_up(asic_count);
    return 0.95 * serial_versions * serial_nonces / (frequency_mhz * 1000.0);
}

#define ASIC_SHARE_FILTER_SIZE 32

typedef struct {
    struct { uint32_t nonce, version; bool used; } entries[ASIC_SHARE_FILTER_SIZE];
    uint32_t next;
} asic_share_filter;

// True the first time a nonce and version are seen among the last
// ASIC_SHARE_FILTER_SIZE shares, false for a repeat the pool would reject as a
// duplicate. No job id in the key: a pool that resends a job (new difficulty,
// clean=0) gets the same work again under another chip job id. Two real shares
// sharing a 32-bit nonce and version within 32 shares are negligible.
static inline bool asic_share_filter_first(asic_share_filter *filter, uint32_t nonce, uint32_t version)
{
    for (uint32_t i = 0; i < ASIC_SHARE_FILTER_SIZE; i++) {
        if (filter->entries[i].used && filter->entries[i].nonce == nonce && filter->entries[i].version == version)
            return false;
    }
    filter->entries[filter->next].nonce = nonce;
    filter->entries[filter->next].version = version;
    filter->entries[filter->next].used = true;
    filter->next = (filter->next + 1) % ASIC_SHARE_FILTER_SIZE;
    return true;
}
