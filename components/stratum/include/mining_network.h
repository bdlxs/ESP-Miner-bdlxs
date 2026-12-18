#ifndef MINING_NETWORK_H
#define MINING_NETWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Persisted values: keep these stable for primary/fallback pool settings. */
typedef enum {
    MINING_NETWORK_AUTO = 0,
    MINING_NETWORK_BITCOIN = 1,
    MINING_NETWORK_PEERCOIN = 2,
    MINING_NETWORK_DIGIBYTE = 3,
    MINING_NETWORK_BITCOIN_CASH = 4,
    MINING_NETWORK_BITCOIN_II = 5,
    MINING_NETWORK_BITCOIN_CASH_II = 6,
    MINING_NETWORK_ECASH = 7,
    MINING_NETWORK_FRACTAL_BITCOIN = 8,
    MINING_NETWORK_MAX = MINING_NETWORK_FRACTAL_BITCOIN,
} mining_network_t;

typedef struct {
    const char *symbol;
    const char *hrp;
    uint8_t pubkey_prefix, script_prefix, decimals;
    const char *cashaddr_prefix;
    bool cashaddr_extended;
} mining_network_params_t;

const mining_network_params_t *mining_network_params(mining_network_t network);
mining_network_t mining_network_resolve(mining_network_t configured, const char *user);
mining_network_t mining_network_resolve_pool(mining_network_t configured, const char *user,
                                             const char *host, uint16_t port);
void mining_network_normalize_address(mining_network_t network, const char *address,
                                      char *output, size_t capacity);
bool mining_pool_is_zpool_sha256(const char *host);
bool mining_network_job_supported(mining_network_t network, uint32_t version);
uint32_t mining_network_version_mask(mining_network_t network, uint32_t mask);

#endif
