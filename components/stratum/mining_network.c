#include "mining_network.h"
#include "cashaddr.h"
#include "libbase58.h"
#include "segwit_addr.h"
#include "bitcoin_hash.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const mining_network_params_t networks[] = {
    [MINING_NETWORK_BITCOIN] = {"BTC", "bc", 0, 5, 8, NULL, false},
    [MINING_NETWORK_PEERCOIN] = {"PPC", "pc", 55, 117, 6, NULL, false},
    [MINING_NETWORK_DIGIBYTE] = {"DGB", "dgb", 30, 63, 8, NULL, false},
    [MINING_NETWORK_BITCOIN_CASH] = {"BCH", NULL, 0, 5, 8, "bitcoincash", true},
    [MINING_NETWORK_BITCOIN_II] = {"BC2", "bc", 0, 5, 8, NULL, false},
    [MINING_NETWORK_BITCOIN_CASH_II] = {"BCH2", NULL, 0, 5, 8, "bitcoincashii", false},
    [MINING_NETWORK_ECASH] = {"XEC", NULL, 0, 5, 2, "ecash", false},
    [MINING_NETWORK_FRACTAL_BITCOIN] = {"FB", "bc", 0, 5, 8, NULL, false},
    // P2SH also accepts the legacy version 5; COIN is 10^7 (10:1 coinswap).
    [MINING_NETWORK_LITECOIN_CASH] = {"LCC", "lcc", 28, 50, 7, NULL, false},
    // BDLXS: own SHA-256d chain (nouvelle-monnaie, src/params.rs).
    [MINING_NETWORK_BDLXS] = {"BXL", "bxl", 53, 73, 8, NULL, false},
};

static bool address_sha256(void *digest, const void *data, size_t size)
{
    sha256_digest(data, size, digest);
    return true;
}

const mining_network_params_t *mining_network_params(mining_network_t network)
{
    if (network <= MINING_NETWORK_AUTO || network > MINING_NETWORK_MAX) network = MINING_NETWORK_BITCOIN;
    return &networks[network];
}

static int base58_version(const char *address, uint8_t bytes[25])
{
    if (!b58_sha256_impl) b58_sha256_impl = address_sha256;
    size_t size = 25;
    size_t length = strlen(address);
    if (!b58tobin(bytes, &size, address, length) || size != 25) return -1;
    return b58check(bytes, size, address, length);
}

mining_network_t mining_network_resolve(mining_network_t configured, const char *user)
{
    if (configured != MINING_NETWORK_AUTO) return configured;
    if (!user) return MINING_NETWORK_BITCOIN;
    char address[128];
    size_t length = strcspn(user, ".");
    if (length >= sizeof(address)) return MINING_NETWORK_BITCOIN;
    memcpy(address, user, length); address[length] = '\0';
    uint8_t bytes[25];
    int version = base58_version(address, bytes);
    if (version == 55 || version == 117) return MINING_NETWORK_PEERCOIN;
    if (version == 30 || version == 63) return MINING_NETWORK_DIGIBYTE;
    if (version == 28 || version == 50) return MINING_NETWORK_LITECOIN_CASH;
    if (version == 53 || version == 73) return MINING_NETWORK_BDLXS;
    int witness_version;
    uint8_t program[40];
    size_t size;
    if (segwit_addr_decode(&witness_version, program, &size, "dgb", address)) return MINING_NETWORK_DIGIBYTE;
    if (segwit_addr_decode(&witness_version, program, &size, "pc", address)) return MINING_NETWORK_PEERCOIN;
    if (segwit_addr_decode(&witness_version, program, &size, "lcc", address)) return MINING_NETWORK_LITECOIN_CASH;
    if (segwit_addr_decode(&witness_version, program, &size, "bxl", address)) return MINING_NETWORK_BDLXS;
    for (mining_network_t network = MINING_NETWORK_BITCOIN_CASH; network <= MINING_NETWORK_MAX; network++) {
        const mining_network_params_t *params = mining_network_params(network);
        bool script_hash;
        if (params->cashaddr_prefix &&
            cashaddr_decode(params->cashaddr_prefix, address, params->cashaddr_extended, &script_hash, program, &size)) {
            return network;
        }
    }
    // Account names and addresses shared by multiple chains default to BTC.
    return MINING_NETWORK_BITCOIN;
}

static mining_network_t bcmonster_network(const char *host, uint16_t port)
{
    static const char domain[] = "bcmonster.com";
    static const char stratum[] = "stratum.bcmonster.com";
    if (!host) return MINING_NETWORK_AUTO;
    size_t length = strlen(host);
    if (length && host[length - 1] == '.') length--;
    if (!((length == sizeof(domain) - 1 && !strncasecmp(host, domain, length)) ||
          (length == sizeof(stratum) - 1 && !strncasecmp(host, stratum, length)))) return MINING_NETWORK_AUTO;

    // https://bcmonster.com/faq.html lists pool, solo, ESP32 and TLS ports.
    switch (port) {
        case 3333: case 3334: case 3335: case 3336: case 3337: case 3338:
        case 3443: case 3444: case 3445: case 3446: case 9989: case 9999:
            return MINING_NETWORK_BITCOIN;
        case 1111: case 1112: case 1113: case 1114: case 1115: case 1116: case 9985: case 9995:
            return MINING_NETWORK_PEERCOIN;
        case 4444: case 4445: case 4446: case 4447: case 4448: case 4449: case 9986: case 9996:
            return MINING_NETWORK_DIGIBYTE;
        case 3555: case 3556: case 3557: case 3558: case 3559: case 3560:
        case 3663: case 3664: case 3667: case 3668: case 9984: case 9994:
            return MINING_NETWORK_BITCOIN_CASH;
        case 7777: case 7778: case 7779: case 7780: case 7781: case 7782: case 9987: case 9997:
            return MINING_NETWORK_BITCOIN_II;
        case 8888: case 8889: case 8890: case 8891: case 8892: case 8893: case 9988: case 9998:
            return MINING_NETWORK_BITCOIN_CASH_II;
        case 2222: case 2223: case 2224: case 2225: case 2226: case 2227: case 9982: case 9992:
            return MINING_NETWORK_ECASH;
        case 5555: case 5556: case 5557: case 5558: case 5559: case 5560: case 9983: case 9993:
            return MINING_NETWORK_FRACTAL_BITCOIN;
        default:
            return MINING_NETWORK_AUTO;
    }
}

mining_network_t mining_network_pool_default(mining_network_t configured, const char *host, uint16_t port)
{
    return configured == MINING_NETWORK_AUTO ? bcmonster_network(host, port) : configured;
}

mining_network_t mining_network_resolve_pool(mining_network_t configured, const char *user,
                                             const char *host, uint16_t port)
{
    return mining_network_resolve(mining_network_pool_default(configured, host, port), user);
}

bool mining_network_user_is_address(const char *user)
{
    if (!user) return false;
    char address[128];
    size_t length = strcspn(user, ".");
    if (!length || length >= sizeof(address)) return false;
    memcpy(address, user, length); address[length] = '\0';
    uint8_t bytes[25];
    if (base58_version(address, bytes) >= 0) return true;
    static const char *const segwit_prefixes[] = {"bc", "tb", "pc", "dgb", "lcc", "bxl"};
    int witness_version;
    uint8_t program[40];
    size_t size;
    for (size_t i = 0; i < sizeof(segwit_prefixes) / sizeof(*segwit_prefixes); i++) {
        if (segwit_addr_decode(&witness_version, program, &size, segwit_prefixes[i], address)) return true;
    }
    for (mining_network_t network = MINING_NETWORK_BITCOIN_CASH; network <= MINING_NETWORK_MAX; network++) {
        const mining_network_params_t *params = mining_network_params(network);
        bool script_hash;
        if (params->cashaddr_prefix &&
            cashaddr_decode(params->cashaddr_prefix, address, params->cashaddr_extended, &script_hash, program, &size)) {
            return true;
        }
    }
    return false;
}

void mining_network_normalize_address(mining_network_t network, const char *address,
                                      char *output, size_t capacity)
{
    if (!capacity) return;
    snprintf(output, capacity, "%s", address);
    uint8_t decoded[25];
    const mining_network_params_t *params = mining_network_params(network);
    if (params->cashaddr_prefix) {
        uint8_t hash[32];
        bool script_hash;
        size_t hash_len;
        if (cashaddr_decode(params->cashaddr_prefix, address, params->cashaddr_extended, &script_hash, hash, &hash_len)) {
            cashaddr_encode(params->cashaddr_prefix, script_hash, hash, hash_len, output, capacity);
        } else {
            int version = base58_version(address, decoded);
            if (version == params->pubkey_prefix || version == params->script_prefix) {
                cashaddr_encode(params->cashaddr_prefix, version == params->script_prefix, decoded + 1, 20, output, capacity);
            }
        }
        return;
    }
    // DigiByte and Litecoin Cash still accept P2SH addresses with Bitcoin's version 5,
    // but their outputs are displayed with their own script version.
    if ((network == MINING_NETWORK_DIGIBYTE || network == MINING_NETWORK_LITECOIN_CASH) &&
        base58_version(address, decoded) == 5) {
        size_t size = capacity;
        b58check_enc(output, &size, params->script_prefix, decoded + 1, 20);
        return;
    }
    int version;
    uint8_t program[40];
    size_t size;
    const char *hrp = params->hrp;
    if (capacity >= 91 && segwit_addr_decode(&version, program, &size, hrp, address))
        segwit_addr_encode(output, hrp, version, program, size);
}

bool mining_pool_is_zpool_sha256(const char *host)
{
    static const char direct[] = "sha256.mine.zpool.ca";
    static const char prefix[] = "sha256.";
    static const char suffix[] = ".mine.zpool.ca";
    if (!host) return false;

    size_t length = strlen(host);
    if (length && host[length - 1] == '.') length--;
    if (length == sizeof(direct) - 1 && !strncasecmp(host, direct, length)) return true;

    size_t start = sizeof(prefix) - 1;
    size_t suffix_length = sizeof(suffix) - 1;
    if (length <= start + suffix_length || strncasecmp(host, prefix, start) ||
        strncasecmp(host + length - suffix_length, suffix, suffix_length)) return false;

    size_t end = length - suffix_length;
    if (end - start > 63 || host[start] == '-' || host[end - 1] == '-') return false;
    for (size_t i = start; i < end; ++i) {
        char c = host[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

// Version bits that select the proof-of-work algorithm. DigiByte: bits 8..11, 2 is
// SHA256d. Litecoin Cash: bits 16..23 (GetPoWType), 0 is SHA256d and 1 MinotaurX.
#define DIGIBYTE_ALGO_BITS 0x00000f00u
#define DIGIBYTE_ALGO_SHA256D 0x00000200u
// Since MinotaurX (ContextualCheckBlockHeader): bits 16..23 hold the block type
// (0 = sha256d) and bits 24..31 must be zero ("old-versionbits"). Only bits 0..15
// may change: a version outside them makes a found block invalid.
#define LITECOIN_CASH_FIXED_BITS 0xffff0000u
// BDLXS: version & 0xe0000000 must be 0x20000000 ("bad-version"); BIP-320 bits roll.
#define BDLXS_TOP_MASK 0xe0000000u
#define BDLXS_TOP_BITS 0x20000000u
#define BDLXS_ROLLING_MASK 0x1fffe000u

bool mining_network_job_supported(mining_network_t network, uint32_t version)
{
    switch (network) {
        case MINING_NETWORK_DIGIBYTE: return (version & DIGIBYTE_ALGO_BITS) == DIGIBYTE_ALGO_SHA256D;
        case MINING_NETWORK_LITECOIN_CASH: return (version & LITECOIN_CASH_FIXED_BITS) == 0;
        case MINING_NETWORK_BDLXS: return (version & BDLXS_TOP_MASK) == BDLXS_TOP_BITS;
        default: return true;
    }
}

// The run of consecutive set bits that starts at the lowest one.
static uint32_t lowest_bit_run(uint32_t mask)
{
    const uint32_t low = mask & -mask;
    return ((mask + low) & ~mask) - low;
}

// Rolling an algorithm bit would hash the job as another algorithm: every share invalid.
uint32_t mining_network_version_mask(mining_network_t network, uint32_t mask)
{
    switch (network) {
        case MINING_NETWORK_DIGIBYTE: return mask & ~DIGIBYTE_ALGO_BITS;
        // Bits 13..15 are all that remains of the BIP-320 range (the BM1370 also rolls
        // only a block starting at bit 13): keep the low block of what the pool grants.
        case MINING_NETWORK_LITECOIN_CASH: return lowest_bit_run(mask & ~LITECOIN_CASH_FIXED_BITS);
        case MINING_NETWORK_BDLXS: return mask & BDLXS_ROLLING_MASK;
        default: return mask;
    }
}
