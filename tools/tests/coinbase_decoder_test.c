#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "coinbase_decoder.h"
#include "libbase58.h"
#include "segwit_addr.h"
#include "utils.h"
#include "fixture.h"

static const char *btc1 = "01000000010000000000000000000000000000000000000000000000000000000000000000ffffffff20020862062f503253482f04b8864e5008";
static const char *btc2 = "072f736c7573682f000000000100f2052a010000001976a914d23fcdf86f7e756a64a7a9688ef9903327048ed988ac00000000";
static char peercoin_user[128];

#ifdef COINBASE_COMPARE_RUST
extern esp_err_t coinbase_process_notification_rust(const mining_notify *, const char *,
    int, const char *, mining_network_t, bool, mining_notification_result_t *);

static void compare_result(const mining_notification_result_t *a, const mining_notification_result_t *b) {
    assert(a->network_difficulty == b->network_difficulty);
    assert(a->block_height == b->block_height);
    assert(a->total_value_satoshis == b->total_value_satoshis);
    assert(a->user_value_satoshis == b->user_value_satoshis);
    assert(a->decoding_enabled == b->decoding_enabled && a->is_peercoin == b->is_peercoin);
    assert(a->network == b->network);
    assert(a->output_count == b->output_count);
    assert((a->scriptsig == NULL) == (b->scriptsig == NULL));
    if (a->scriptsig) assert(strcmp(a->scriptsig, b->scriptsig) == 0);
    for (int i = 0; i < a->output_count; i++) {
        assert(a->outputs[i].value_satoshis == b->outputs[i].value_satoshis);
        assert(a->outputs[i].is_user_output == b->outputs[i].is_user_output);
        assert(strcmp(a->outputs[i].address, b->outputs[i].address) == 0);
    }
}
#endif

static esp_err_t decode_network(const char *first, const char *second, const char *extra,
                        int extra2, const char *user, mining_network_t network, bool outputs, mining_notification_result_t *result) {
    mining_notify job = {.coinbase_1 = (char *)first, .coinbase_2 = (char *)second, .target = PPC_TARGET};
    memset(result, 0, sizeof(*result));
    esp_err_t status = coinbase_process_notification(&job, extra, extra2, user, network, outputs, result);
#ifdef COINBASE_COMPARE_RUST
    mining_notification_result_t other = {0};
    esp_err_t other_status = coinbase_process_notification_rust(&job, extra, extra2, user, network, outputs, &other);
    assert(status == other_status);
    compare_result(result, &other);
    free(other.scriptsig);
#endif
    return status;
}

static esp_err_t decode(const char *first, const char *second, const char *extra,
                        int extra2, const char *user, bool outputs, mining_notification_result_t *result) {
    return decode_network(first, second, extra, extra2, user, MINING_NETWORK_AUTO, outputs, result);
}

static void test_compactsize(void) {
    const uint8_t encoded[] = {0xfe, 0xff, 0xff, 0xff, 0xff};
    size_t offset = 0;
    uint64_t value;
    assert(coinbase_decode_varint(encoded, sizeof(encoded), &offset, &value));
    assert(value == UINT32_MAX && offset == sizeof(encoded));
    for (size_t length = 0; length < sizeof(encoded); length++) {
        offset = 0;
        assert(!coinbase_decode_varint(encoded, length, &offset, &value));
        assert(offset == 0);
    }
    const uint8_t noncanonical[] = {0xfd, 1, 0};
    offset = 0;
    assert(!coinbase_decode_varint(noncanonical, sizeof(noncanonical), &offset, &value));
}

static void test_height_without_chain(void) {
    assert(coinbase_extract_height(btc1, 8) == 25096);
    assert(coinbase_extract_height(PPC_COINBASE_1, 10) == PPC_HEIGHT);
    assert(coinbase_extract_height(DGB_COINBASE_1, 10) == DGB_HEIGHT);
    assert(coinbase_extract_height(DGB_COINBASE_1, 100) == 0);
    assert(coinbase_extract_height(NULL, 8) == 0);

    char prefix[256];
    snprintf(prefix, sizeof(prefix), "010000000001%s", btc1 + 8);
    assert(coinbase_extract_height(prefix, 8) == 25096);
    // The declaration says three bytes, but the positive number needs only two.
    snprintf(prefix, sizeof(prefix), "%.84s03086200%s", btc1, btc1 + 90);
    assert(coinbase_extract_height(prefix, 8) == 0);
    snprintf(prefix, sizeof(prefix), "%.84s0208e2%s", btc1, btc1 + 90);
    assert(coinbase_extract_height(prefix, 8) == 0);
    snprintf(prefix, sizeof(prefix), "%.88s", btc1);
    assert(coinbase_extract_height(prefix, 8) == 0);
    snprintf(prefix, sizeof(prefix), "%s", btc1);
    prefix[20] = '1'; // Not the null prevout of a coinbase transaction.
    assert(coinbase_extract_height(prefix, 8) == 0);
}

static void test_bitcoin(void) {
    mining_notification_result_t result;
    for (int outputs = 0; outputs <= 1; outputs++) {
        assert(decode(btc1, btc2, "e9695791", 4, "bc1qexample.worker", outputs, &result) == ESP_OK);
        assert(!result.is_peercoin && result.block_height == 25096);
        assert(result.total_value_satoshis == 5000000000ULL);
        assert(result.output_count == outputs);
        assert(strstr(result.scriptsig, "/slush/"));
        free(result.scriptsig);
    }
    char witness1[256], witness2[512];
    snprintf(witness1, sizeof(witness1), "010000000001%s", btc1 + 8);
    size_t body_len = strlen(btc2) - 8;
    memcpy(witness2, btc2, body_len);
    witness2[body_len] = 0;
    strcat(witness2, "0120000000000000000000000000000000000000000000000000000000000000000000000000");
    assert(decode(witness1, witness2, "e9695791", 4, "bc1qexample.worker", true, &result) == ESP_OK);
    assert(result.block_height == 25096 && result.total_value_satoshis == 5000000000ULL);
    free(result.scriptsig);
    // Initialize the production Base58 SHA256 callback via the normal decoder.
    uint8_t hash[20] = {0};
    size_t size = sizeof(peercoin_user);
    assert(b58check_enc(peercoin_user, &size, 55, hash, sizeof(hash)));
    strcat(peercoin_user, ".worker");
}

static void test_peercoin(void) {
    mining_notification_result_t result;
    for (int outputs = 0; outputs <= 1; outputs++) {
        assert(decode(PPC_COINBASE_1, PPC_COINBASE_2, "000000000000", 4, peercoin_user, outputs, &result) == ESP_OK);
        assert(result.is_peercoin && result.block_height == PPC_HEIGHT);
        assert(result.total_value_satoshis == PPC_TOTAL);
        assert(result.output_count == outputs * 2);
        if (outputs) {
            assert(strcmp(result.outputs[1].address, PPC_PAYOUT_ADDRESS) == 0);
            assert(result.outputs[1].value_satoshis == PPC_TOTAL);
        }
        assert(strstr(result.scriptsig, "/BCMonster/"));
        assert(isfinite(result.network_difficulty) && result.network_difficulty > 1);
        free(result.scriptsig);
    }
    // Peercoin v3 removed nTime from the serialization.
    char version3[sizeof(PPC_COINBASE_1)];
    strcpy(version3, "03000000");
    strcat(version3, PPC_COINBASE_1 + 16);
    assert(decode(version3, PPC_COINBASE_2, "000000000000", 4, peercoin_user, true, &result) == ESP_OK);
    assert(result.is_peercoin && result.block_height == PPC_HEIGHT && result.total_value_satoshis == PPC_TOTAL);
    free(result.scriptsig);
    // A pool account name (not an address) under automatic selection still decodes
    // a Peercoin job: its v1 coinbase serializes nTime after nVersion.
    assert(decode(PPC_COINBASE_1, PPC_COINBASE_2, "000000000000", 4, "Pinvalid.worker", true, &result) == ESP_OK);
    assert(result.is_peercoin && result.network == MINING_NETWORK_PEERCOIN && result.block_height == PPC_HEIGHT);
    assert(result.user_value_satoshis == 0);
    free(result.scriptsig);
    // Captured from a merge-mined Peercoin pool (account.worker login, fabe6d6d tag).
    static const char *dutch1 = "01000000afc6296b010000000000000000000000000000000000000000000000000000000000000000ffffffff570311d90d04afc6296b0afabe6d6da80e39ceb2535d884b92c91c02b3f6fed288138e3ac48b37e1352eee1d57076d0001000000000000";
    static const char *dutch2 = "b503142f4d696e696e672d44757463682f2d50504c4e530000000001c025270200000000232103cfa7d3e19d5cc5396d4a89f023b5968967bd10cef2aca448ee94b589b18d545cac00000000";
    for (int outputs = 0; outputs <= 1; outputs++) {
        assert(decode(dutch1, dutch2, "28000000a8c5", 4, "account.worker1", outputs, &result) == ESP_OK);
        assert(result.is_peercoin && result.block_height == 907537 && result.total_value_satoshis == 36120000);
        assert(strstr(result.scriptsig, "/Mining-Dutch/-PPLNS"));
        free(result.scriptsig);
    }
    // A Bitcoin address keeps the Bitcoin layout: no Peercoin retry.
    assert(decode(dutch1, dutch2, "28000000a8c5", 4, "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4.worker", true, &result) != ESP_OK);
    // A Bitcoin job with an account name is still decoded as Bitcoin.
    assert(decode(btc1, btc2, "e9695791", 4, "account.worker1", true, &result) == ESP_OK);
    assert(!result.is_peercoin && result.network == MINING_NETWORK_BITCOIN && result.block_height == 25096);
    free(result.scriptsig);
}

static void test_digibyte(void) {
    mining_notification_result_t result;
    for (int outputs = 0; outputs <= 1; outputs++) {
        assert(decode(DGB_COINBASE_1, DGB_COINBASE_2, DGB_EXTRANONCE1, DGB_EXTRANONCE2_LEN,
                      DGB_PAYOUT_ADDRESS ".worker", outputs, &result) == ESP_OK);
        assert(result.network == MINING_NETWORK_DIGIBYTE && !result.is_peercoin);
        assert(result.block_height == DGB_HEIGHT && result.total_value_satoshis == DGB_TOTAL);
        assert(result.output_count == (outputs ? 3 : 0));
        assert(strstr(result.scriptsig, "/BCMonster/"));
        assert(result.user_value_satoshis == (outputs ? DGB_TOTAL : 0));
        if (outputs) {
            assert(!strcmp(result.outputs[2].address, DGB_PAYOUT_ADDRESS));
            assert(result.outputs[2].is_user_output);
        }
        free(result.scriptsig);
    }
    assert(mining_pool_is_zpool_sha256("sha256.mine.zpool.ca"));
    assert(mining_pool_is_zpool_sha256("SHA256.eu.mine.zpool.ca."));
    assert(mining_pool_is_zpool_sha256("sha256.na.mine.zpool.ca"));
    assert(!mining_pool_is_zpool_sha256("sha256.eu.mine.zpool.ca.example"));
    assert(!mining_pool_is_zpool_sha256("sha256.eu.attacker.mine.zpool.ca"));
    assert(!mining_pool_is_zpool_sha256("sha256.-eu.mine.zpool.ca"));
    assert(!mining_pool_is_zpool_sha256("scrypt.eu.mine.zpool.ca"));
    assert(!mining_pool_is_zpool_sha256("stratum.bcmonster.com"));
    assert(!mining_pool_is_zpool_sha256(NULL));
    assert(mining_network_job_supported(MINING_NETWORK_AUTO, 0x20000000));
    assert(mining_network_job_supported(MINING_NETWORK_AUTO, 0x20000202));
    assert(mining_network_version_mask(MINING_NETWORK_AUTO, 0x1fffe000) == 0x1fffe000);
    assert(!strcmp(mining_network_params(MINING_NETWORK_DIGIBYTE)->symbol, "DGB"));
    assert(mining_network_params(MINING_NETWORK_DIGIBYTE)->decimals == 8);
    assert(decode_network(DGB_COINBASE_1, DGB_COINBASE_2, DGB_EXTRANONCE1, DGB_EXTRANONCE2_LEN,
                          "pool-account.worker", MINING_NETWORK_DIGIBYTE, true, &result) == ESP_OK);
    assert(result.network == MINING_NETWORK_DIGIBYTE && result.user_value_satoshis == 0);
    free(result.scriptsig);
    char upper[128];
    strcpy(upper, DGB_PAYOUT_ADDRESS);
    for (char *p = upper; *p; p++) *p = toupper((unsigned char)*p);
    strcat(upper, ".worker");
    assert(decode(DGB_COINBASE_1, DGB_COINBASE_2, DGB_EXTRANONCE1, DGB_EXTRANONCE2_LEN,
                  upper, true, &result) == ESP_OK);
    assert(result.network == MINING_NETWORK_DIGIBYTE && result.user_value_satoshis == DGB_TOTAL);
    free(result.scriptsig);

    const struct { const char *script, *address; } vectors[] = {
        {"76a914000000000000000000000000000000000000000088ac", "D596YFweJQuHY1BbjazZYmAbt8jJPbKehC"},
        {"a914000000000000000000000000000000000000000087", "SMJ12qn9jNCCXJnTYRz5Yu9ZenERqvYwfg"},
        {"210279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798ac", "DFpN6QqFfUm3gKNaxN6tNcab1FArL9cZLE"},
        {"00200000000000000000000000000000000000000000000000000000000000000000", "dgb1qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqkayj5c"},
        {"51200101010101010101010101010101010101010101010101010101010101010101", "dgb1pqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqsecap6x"},
    };
    for (size_t i = 0; i < sizeof(vectors) / sizeof(*vectors); i++) {
        assert(mining_network_resolve(MINING_NETWORK_AUTO, vectors[i].address) == MINING_NETWORK_DIGIBYTE);
        char second[512];
        snprintf(second, sizeof(second), "072f736c7573682f00000000010100000000000000%02x%s00000000",
                 (unsigned)(strlen(vectors[i].script) / 2), vectors[i].script);
        assert(decode_network(btc1, second, "e9695791", 4, vectors[i].address,
                              MINING_NETWORK_DIGIBYTE, true, &result) == ESP_OK);
        assert(result.output_count == 1 && result.total_value_satoshis == 1);
        assert(!strcmp(result.outputs[0].address, vectors[i].address));
        assert(result.user_value_satoshis == 1);
        free(result.scriptsig);
        if (i == 1) { // Legacy DigiByte P2SH shares Bitcoin's version byte 5.
            const char *legacy = "31h1vYVSYuKP6AhS86fbRdMw9XHieotbST";
            assert(mining_network_resolve(MINING_NETWORK_AUTO, legacy) == MINING_NETWORK_BITCOIN);
            assert(decode_network(btc1, second, "e9695791", 4, legacy,
                                  MINING_NETWORK_DIGIBYTE, true, &result) == ESP_OK);
            assert(result.user_value_satoshis == 1 && !strcmp(result.outputs[0].address, vectors[i].address));
            free(result.scriptsig);
        }
    }
    char invalid[128]; strcpy(invalid, DGB_PAYOUT_ADDRESS);
    invalid[strlen(invalid) - 1] = invalid[strlen(invalid) - 1] == 'q' ? 'p' : 'q';
    assert(mining_network_resolve(MINING_NETWORK_AUTO, invalid) == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve(MINING_NETWORK_DIGIBYTE, "account.worker") == MINING_NETWORK_DIGIBYTE);
    assert(mining_network_resolve(MINING_NETWORK_BITCOIN, DGB_PAYOUT_ADDRESS) == MINING_NETWORK_BITCOIN);
    for (unsigned algo = 0; algo < 16; algo++)
        assert(mining_network_job_supported(MINING_NETWORK_DIGIBYTE, 0x20000002 | (algo << 8)) == (algo == 2));
    assert(mining_network_version_mask(MINING_NETWORK_DIGIBYTE, UINT32_MAX) == 0xfffff0ffu);
    assert(mining_network_version_mask(MINING_NETWORK_BITCOIN, UINT32_MAX) == UINT32_MAX);
    assert(mining_network_version_mask(MINING_NETWORK_DIGIBYTE, 0x1fffe000) == 0x1fffe000);
    assert(decode_network(btc1, btc2, "e9695791", 4, "account", MINING_NETWORK_MAX + 1, true, &result) == ESP_ERR_INVALID_ARG);
    for (size_t n = 0; n < strlen(DGB_COINBASE_2); n += 2) {
        char truncated[sizeof(DGB_COINBASE_2)];
        memcpy(truncated, DGB_COINBASE_2, n); truncated[n] = 0;
        assert(decode(DGB_COINBASE_1, truncated, DGB_EXTRANONCE1, DGB_EXTRANONCE2_LEN,
                      DGB_PAYOUT_ADDRESS, true, &result) != ESP_OK);
        free(result.scriptsig);
    }
}

// Litecoin Cash: src/chainparams.cpp (base58 28/5/50, bech32 "lcc"), src/amount.h
// (COIN = 10^7) and src/primitives/block.h (PoW type in nVersion bits 16..23).
static void test_litecoin_cash(void) {
    const mining_network_params_t *lcc = mining_network_params(MINING_NETWORK_LITECOIN_CASH);
    assert(!strcmp(lcc->symbol, "LCC") && !strcmp(lcc->hrp, "lcc") && lcc->decimals == 7);
    assert(lcc->pubkey_prefix == 28 && lcc->script_prefix == 50 && !lcc->cashaddr_prefix);

    uint8_t hash[20];
    for (int i = 0; i < 20; i++) hash[i] = (uint8_t)(i * 7 + 1);
    char p2pkh[64], p2sh[64], legacy_p2sh[64], bech32[96], hash_hex[41];
    size_t size = sizeof(p2pkh); assert(b58check_enc(p2pkh, &size, 28, hash, 20) && p2pkh[0] == 'C');
    size = sizeof(p2sh); assert(b58check_enc(p2sh, &size, 50, hash, 20) && p2sh[0] == 'M');
    size = sizeof(legacy_p2sh); assert(b58check_enc(legacy_p2sh, &size, 5, hash, 20) && legacy_p2sh[0] == '3');
    assert(segwit_addr_encode(bech32, "lcc", 0, hash, 20) && !strncmp(bech32, "lcc1q", 5));
    for (int i = 0; i < 20; i++) sprintf(hash_hex + 2 * i, "%02x", hash[i]);

    // Addresses select the network under automatic selection and count as addresses.
    char user[128];
    const char *own[] = {p2pkh, p2sh, bech32};
    for (size_t i = 0; i < 3; i++) {
        snprintf(user, sizeof(user), "%s.rig", own[i]);
        assert(mining_network_resolve(MINING_NETWORK_AUTO, user) == MINING_NETWORK_LITECOIN_CASH);
        assert(mining_network_user_is_address(user));
    }
    // Version 5 is shared with Bitcoin: automatic selection keeps Bitcoin.
    assert(mining_network_resolve(MINING_NETWORK_AUTO, legacy_p2sh) == MINING_NETWORK_BITCOIN);

    // Outputs decode to Litecoin Cash addresses and credit the user, whatever the P2SH form.
    const struct { const char *script_format, *address, *user; } outputs[] = {
        {"76a914%s88ac", p2pkh, p2pkh},
        {"a914%s87", p2sh, p2sh},
        {"a914%s87", p2sh, legacy_p2sh},
        {"0014%s", bech32, bech32},
    };
    mining_notification_result_t result;
    for (size_t i = 0; i < sizeof(outputs) / sizeof(*outputs); i++) {
        char script[64], second[512];
        snprintf(script, sizeof(script), outputs[i].script_format, hash_hex);
        snprintf(second, sizeof(second), "072f736c7573682f00000000010100000000000000%02x%s00000000",
                 (unsigned)(strlen(script) / 2), script);
        snprintf(user, sizeof(user), "%s.worker", outputs[i].user);
        assert(decode_network(btc1, second, "e9695791", 4, user,
                              MINING_NETWORK_LITECOIN_CASH, true, &result) == ESP_OK);
        assert(result.network == MINING_NETWORK_LITECOIN_CASH && !result.is_peercoin);
        assert(result.output_count == 1 && !strcmp(result.outputs[0].address, outputs[i].address));
        assert(result.outputs[0].is_user_output && result.user_value_satoshis == 1);
        free(result.scriptsig);
    }

    // Only SHA-256d jobs (PoW type 0) can be mined; MinotaurX (1) and unknown types cannot.
    // Real LCC jobs (thesatoshipool, fenixpool) use version 0: bits 16..31 must stay zero.
    assert(mining_network_job_supported(MINING_NETWORK_LITECOIN_CASH, 0x00000000));
    assert(mining_network_job_supported(MINING_NETWORK_LITECOIN_CASH, 0x0000e002));
    for (unsigned type = 1; type < 256; type++)
        assert(!mining_network_job_supported(MINING_NETWORK_LITECOIN_CASH, type << 16));
    assert(!mining_network_job_supported(MINING_NETWORK_LITECOIN_CASH, 0x20000000)); // old-versionbits
    assert(!mining_network_job_supported(MINING_NETWORK_LITECOIN_CASH, 0x01000000));
    assert(mining_network_job_supported(MINING_NETWORK_BITCOIN, 0x20010000));
    // Rolling never touches bits 16..31 (block type, zero top byte): bits 13..15 remain.
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, 0x1fffe000) == 0x0000e000);
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, 0x0000e000) == 0x0000e000);
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, 0x0700e000) == 0x0000e000);
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, 0x1f000000) == 0);
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, 0x00ff0000) == 0);
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, 0) == 0);
    assert(mining_network_version_mask(MINING_NETWORK_LITECOIN_CASH, UINT32_MAX) == 0x0000ffffu);
}

// BDLXS (BXL): own SHA-256d chain, ../Jeux/nouvelle-monnaie src/params.rs (base58 53/73,
// bech32 "bxl", COIN = 10^8). Consensus: version top bits 001, rolling mask 0x1fffe000.
static void test_bdlxs(void) {
    const mining_network_params_t *bdl = mining_network_params(MINING_NETWORK_BDLXS);
    assert(!strcmp(bdl->symbol, "BXL") && !strcmp(bdl->hrp, "bxl") && bdl->decimals == 8);
    assert(bdl->pubkey_prefix == 53 && bdl->script_prefix == 73 && !bdl->cashaddr_prefix);

    uint8_t hash[20];
    for (int i = 0; i < 20; i++) hash[i] = (uint8_t)(i * 11 + 3);
    char p2pkh[64], p2sh[64], bech32[96], hash_hex[41];
    size_t size = sizeof(p2pkh); assert(b58check_enc(p2pkh, &size, 53, hash, 20) && p2pkh[0] == 'N');
    size = sizeof(p2sh); assert(b58check_enc(p2sh, &size, 73, hash, 20) && p2sh[0] == 'W');
    assert(segwit_addr_encode(bech32, "bxl", 0, hash, 20) && !strncmp(bech32, "bxl1q", 5));
    for (int i = 0; i < 20; i++) sprintf(hash_hex + 2 * i, "%02x", hash[i]);

    char user[128];
    const char *own[] = {p2pkh, p2sh, bech32};
    for (size_t i = 0; i < 3; i++) {
        snprintf(user, sizeof(user), "%s.bitaxe", own[i]);
        assert(mining_network_resolve(MINING_NETWORK_AUTO, user) == MINING_NETWORK_BDLXS);
        assert(mining_network_user_is_address(user));
    }

    const struct { const char *script_format, *address; } outputs[] = {
        {"76a914%s88ac", p2pkh},
        {"a914%s87", p2sh},
        {"0014%s", bech32},
    };
    mining_notification_result_t result;
    for (size_t i = 0; i < sizeof(outputs) / sizeof(*outputs); i++) {
        char script[64], second[512];
        snprintf(script, sizeof(script), outputs[i].script_format, hash_hex);
        snprintf(second, sizeof(second), "072f736c7573682f00000000010100000000000000%02x%s00000000",
                 (unsigned)(strlen(script) / 2), script);
        snprintf(user, sizeof(user), "%s.bitaxe", outputs[i].address);
        assert(decode_network(btc1, second, "e9695791", 4, user,
                              MINING_NETWORK_BDLXS, true, &result) == ESP_OK);
        assert(result.network == MINING_NETWORK_BDLXS && !result.is_peercoin);
        assert(result.output_count == 1 && !strcmp(result.outputs[0].address, outputs[i].address));
        assert(result.outputs[0].is_user_output && result.user_value_satoshis == 1);
        free(result.scriptsig);
    }

    // Real job from the BDLXS node at height 4: BIP34 writes heights 1..16 as OP_1..OP_16.
    {
        const char *coinb1 = "01000000010000000000000000000000000000000000000000000000000000000000000000"
                             "ffffffff1154072f42444c58532f";
        const char *coinb2 = "ffffffff0100f2052a01000000160014cc9a39e1719a2f6b46f965d0c6aad8c2482c8fd600000000";
        const char *payout = "bxl1qejdrnct3nghkk3hevhgvd2kccfyzer7k0df65g";
        snprintf(user, sizeof(user), "%s.bitaxe", payout);
        assert(decode_network(coinb1, coinb2, "00000002", 4, user, MINING_NETWORK_BDLXS, true, &result) == ESP_OK);
        assert(result.block_height == 4 && result.output_count == 1);
        assert(!strcmp(result.outputs[0].address, payout) && result.outputs[0].is_user_output);
        assert(result.user_value_satoshis == 5000000000ULL);
        assert(strstr(result.scriptsig, "/BDLXS/"));
        free(result.scriptsig);
    }

    // A block whose version does not start with bits 001 is invalid ("bad-version").
    assert(mining_network_job_supported(MINING_NETWORK_BDLXS, 0x20000000));
    assert(mining_network_job_supported(MINING_NETWORK_BDLXS, 0x3fffe000));
    assert(!mining_network_job_supported(MINING_NETWORK_BDLXS, 0x00000000));
    assert(!mining_network_job_supported(MINING_NETWORK_BDLXS, 0x40000000));
    assert(!mining_network_job_supported(MINING_NETWORK_BDLXS, 0x60000000));
    // The whole BIP-320 range rolls (the BM1370 at full speed); the top bits never do.
    assert(mining_network_version_mask(MINING_NETWORK_BDLXS, 0x1fffe000) == 0x1fffe000);
    assert(mining_network_version_mask(MINING_NETWORK_BDLXS, UINT32_MAX) == 0x1fffe000);
    assert(mining_network_version_mask(MINING_NETWORK_BDLXS, 0x0000e000) == 0x0000e000);
    assert(mining_network_version_mask(MINING_NETWORK_BDLXS, 0) == 0);
}

static void test_account_names(void) {
    assert(mining_network_user_is_address("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4.worker"));
    assert(mining_network_user_is_address("31h1vYVSYuKP6AhS86fbRdMw9XHieotbST"));
    assert(mining_network_user_is_address(peercoin_user));
    assert(mining_network_user_is_address(DGB_PAYOUT_ADDRESS ".rig"));
    assert(mining_network_user_is_address("QQS3KAX2G6R0S8HA54JPWELUSNH3DKH7PVU23RZRRU.worker"));
    assert(mining_network_user_is_address("ecash:qqs3kax2g6r0s8ha54jpwelusnh3dkh7pv989gee9t"));
    assert(!mining_network_user_is_address("account.worker1"));
    assert(!mining_network_user_is_address("Pinvalid.worker"));
    assert(!mining_network_user_is_address(""));
    assert(!mining_network_user_is_address(NULL));
    // The pool host decides only for automatic selection; addresses are not read here.
    assert(mining_network_pool_default(MINING_NETWORK_AUTO, "stratum.bcmonster.com", 1111) == MINING_NETWORK_PEERCOIN);
    assert(mining_network_pool_default(MINING_NETWORK_AUTO, "europe.mining-dutch.nl", 9996) == MINING_NETWORK_AUTO);
    assert(mining_network_pool_default(MINING_NETWORK_BITCOIN, "stratum.bcmonster.com", 1111) == MINING_NETWORK_BITCOIN);
}

static void test_bcmonster_networks(void) {
    const struct {
        mining_network_t coin;
        const char *symbol;
        uint8_t decimals;
        uint16_t pool, solo;
        const char *script, *address, *user;
    } vectors[] = {
        {MINING_NETWORK_BITCOIN_CASH, "BCH", 8, 3555, 3557,
         "76a914211b74ca4686f81efda5641767fc84ef16dafe0b88ac",
         "bitcoincash:qqs3kax2g6r0s8ha54jpwelusnh3dkh7pvu23rzrru",
         "QQS3KAX2G6R0S8HA54JPWELUSNH3DKH7PVU23RZRRU.worker"},
        {MINING_NETWORK_BITCOIN_CASH, "BCH", 8, 3555, 3557,
         "aa20010101010101010101010101010101010101010101010101010101010101010187",
         "bitcoincash:pvqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszhczagydq",
         "bitcoincash:pvqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszhczagydq"},
        {MINING_NETWORK_BITCOIN_CASH_II, "BCH2", 8, 8888, 8890,
         "a914211b74ca4686f81efda5641767fc84ef16dafe0b87",
         "bitcoincashii:pqs3kax2g6r0s8ha54jpwelusnh3dkh7pvex4af7l0",
         "pqs3kax2g6r0s8ha54jpwelusnh3dkh7pvex4af7l0"},
        {MINING_NETWORK_ECASH, "XEC", 2, 2222, 2224,
         "76a914211b74ca4686f81efda5641767fc84ef16dafe0b88ac",
         "ecash:qqs3kax2g6r0s8ha54jpwelusnh3dkh7pv989gee9t",
         "ecash:qqs3kax2g6r0s8ha54jpwelusnh3dkh7pv989gee9t.worker"},
        {MINING_NETWORK_BITCOIN_II, "BC2", 8, 7777, 7779,
         "0014751e76e8199196d454941c45d1b3a323f1433bd6",
         "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4.worker"},
        {MINING_NETWORK_FRACTAL_BITCOIN, "FB", 8, 5555, 5557,
         "a914000000000000000000000000000000000000000087",
         "31h1vYVSYuKP6AhS86fbRdMw9XHieotbST", "31h1vYVSYuKP6AhS86fbRdMw9XHieotbST.worker"},
    };
    for (size_t i = 0; i < sizeof(vectors) / sizeof(*vectors); i++) {
        mining_network_t coin = vectors[i].coin;
        const mining_network_params_t *params = mining_network_params(coin);
        assert(!strcmp(params->symbol, vectors[i].symbol) && params->decimals == vectors[i].decimals);
        assert(mining_network_resolve_pool(MINING_NETWORK_AUTO, "account.worker", "bcmonster.com", vectors[i].pool) == coin);
        mining_network_t network = mining_network_resolve_pool(
            MINING_NETWORK_AUTO, vectors[i].user, "STRATUM.BCMONSTER.COM.", vectors[i].solo);
        assert(network == coin);
        assert(mining_network_resolve(MINING_NETWORK_AUTO, vectors[i].user) ==
               (params->cashaddr_prefix ? coin : MINING_NETWORK_BITCOIN));

        char second[256];
        snprintf(second, sizeof(second), "072f736c7573682f00000000010100000000000000%02x%s00000000",
                 (unsigned)(strlen(vectors[i].script) / 2), vectors[i].script);
        mining_notification_result_t result;
        assert(decode_network(btc1, second, "e9695791", 4, vectors[i].user, network, true, &result) == ESP_OK);
        assert(result.network == coin && result.block_height == 25096);
        assert(result.output_count == 1 && result.total_value_satoshis == 1 && result.user_value_satoshis == 1);
        assert(result.outputs[0].is_user_output && !strcmp(result.outputs[0].address, vectors[i].address));
        free(result.scriptsig);
    }
    assert(mining_network_resolve_pool(MINING_NETWORK_AUTO, "account", "bcmonster.com.evil.test", 7777) == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve_pool(MINING_NETWORK_AUTO, "account", "bcmonster.com", 4446) == MINING_NETWORK_DIGIBYTE);
    assert(mining_network_resolve_pool(MINING_NETWORK_AUTO, "account", "bcmonster.com", 1113) == MINING_NETWORK_PEERCOIN);
    assert(mining_network_resolve_pool(MINING_NETWORK_BITCOIN, vectors[0].user, "bcmonster.com", 3555) == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve_pool(MINING_NETWORK_AUTO, vectors[0].user, "bcmonster.com", 3333) == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve_pool(MINING_NETWORK_AUTO, vectors[0].user, "bcmonster.com", 1234) == MINING_NETWORK_BITCOIN_CASH);
    assert(mining_network_resolve(MINING_NETWORK_AUTO, "bitcoincash:QQS3KAX2G6R0S8HA54JPWELUSNH3DKH7PVU23RZRRU") == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve(MINING_NETWORK_AUTO, "bitcoincash:qqs3kax2g6r0s8ha54jpwelusnh3dkh7pvu23rzrrq") == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve(MINING_NETWORK_AUTO, "bitcoincash:qqs3kax2g6r0s8ha54jpwelusnh3dkh7pd0fggmqsa") == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve(MINING_NETWORK_AUTO, "bitcoincash:qys3kax2g6r0s8ha54jpwelusnh3dkh7pvnn5x947u") == MINING_NETWORK_BITCOIN);
    assert(mining_network_resolve(MINING_NETWORK_AUTO, "ecash:pvqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszqgpqyqszd99kqr42") == MINING_NETWORK_BITCOIN);

    char normalized[MAX_ADDRESS_STRING_LEN];
    mining_network_normalize_address(MINING_NETWORK_BITCOIN_CASH, "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa", normalized, sizeof(normalized));
    assert(!strcmp(normalized, "bitcoincash:qp3wjpa3tjlj042z2wv7hahsldgwhwy0rq9sywjpyy"));
    mining_network_normalize_address(MINING_NETWORK_BITCOIN_CASH, "bitcoincash:zqs3kax2g6r0s8ha54jpwelusnh3dkh7pvmqzav9u0",
                                     normalized, sizeof(normalized));
    assert(!strcmp(normalized, vectors[0].address));
}

static void test_addresses_and_output_limit(void) {
    // Replace the real pool outputs with eight P2PKH outputs, each worth 1 PPC.
    // Total/user amounts include every output; only the six display entries are capped.
    char second[1024] = "0b2f42434d6f6e737465722f0000000008";
    const char *output = "40420f00000000001976a914000000000000000000000000000000000000000088ac";
    for (int i = 0; i < 8; i++) strcat(second, output);
    strcat(second, "00000000");
    mining_notification_result_t result;
    assert(decode(PPC_COINBASE_1, second, "000000000000", 4, peercoin_user, true, &result) == ESP_OK);
    assert(result.output_count == MAX_COINBASE_TX_OUTPUTS);
    assert(result.total_value_satoshis == 8000000 && result.user_value_satoshis == 8000000);
    assert(result.outputs[0].address[0] == 'P' && result.outputs[0].is_user_output);
    free(result.scriptsig);
    // A different address with the same prefix must not be treated as our payout.
    char wrong_user[128];
    uint8_t different_hash[20] = {1};
    size_t size = sizeof(wrong_user);
    assert(b58check_enc(wrong_user, &size, 55, different_hash, sizeof(different_hash)));
    strcat(wrong_user, ".worker");
    assert(decode(PPC_COINBASE_1, second, "000000000000", 4, wrong_user, true, &result) == ESP_OK);
    assert(result.user_value_satoshis == 0);
    free(result.scriptsig);
}

static void test_p2pk_addresses(void) {
    // secp256k1 generator G: compressed and uncompressed encodings have
    // different key-hash addresses. The expected vectors are independent
    // of the production codec (OpenSSL/hashlib + Base58Check).
    const char *compressed = "210279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798ac";
    const char *uncompressed = "410479be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8ac";
    uint8_t script[67];
    char address[MAX_ADDRESS_STRING_LEN];
    hex2bin(compressed, script, 35);
    coinbase_decode_address_from_scriptpubkey(script, 35, address, sizeof(address));
    assert(strcmp(address, "1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH") == 0);
    script[1] = 0x04; // Wrong key header for a 33-byte key.
    coinbase_decode_address_from_scriptpubkey(script, 35, address, sizeof(address));
    assert(strncmp(address, "UNKNOWN:", 8) == 0);
    hex2bin(compressed, script, 35);
    script[34] = 0xad; // CHECKSIGVERIFY is not the supported P2PK template.
    coinbase_decode_address_from_scriptpubkey(script, 35, address, sizeof(address));
    assert(strncmp(address, "UNKNOWN:", 8) == 0);
    hex2bin(uncompressed, script, sizeof(script));
    coinbase_decode_address_from_scriptpubkey(script, sizeof(script), address, sizeof(address));
    assert(strcmp(address, "1EHNa6Q4Jz2uvNExL497mE43ikXhwF6kZm") == 0);
    coinbase_decode_address_from_scriptpubkey(script, sizeof(script) - 1, address, sizeof(address));
    assert(strncmp(address, "UNKNOWN:", 8) == 0);
}

static void test_truncation_and_mutation(void) {
    mining_notification_result_t result;
    for (size_t i = 0; i < strlen(PPC_COINBASE_1); i++) {
        char first[sizeof(PPC_COINBASE_1)];
        memcpy(first, PPC_COINBASE_1, i); first[i] = 0;
        assert(decode(first, PPC_COINBASE_2, "000000000000", 4, peercoin_user, true, &result) != ESP_OK);
        assert(result.block_height == 0 && result.output_count == 0);
        free(result.scriptsig);
    }
    for (size_t i = 0; i < strlen(PPC_COINBASE_2); i++) {
        char second[sizeof(PPC_COINBASE_2)];
        memcpy(second, PPC_COINBASE_2, i); second[i] = 0;
        assert(decode(PPC_COINBASE_1, second, "000000000000", 4, peercoin_user, true, &result) != ESP_OK);
        assert(result.block_height == 0 && result.total_value_satoshis == 0);
        free(result.scriptsig);
    }
    assert(decode(PPC_COINBASE_1, PPC_COINBASE_2, "zz", 4, peercoin_user, true, &result) != ESP_OK);
    assert(decode(PPC_COINBASE_1, PPC_COINBASE_2, "00", -1, peercoin_user, true, &result) != ESP_OK);
    assert(decode(PPC_COINBASE_1, PPC_COINBASE_2, "00", INT32_MAX, peercoin_user, true, &result) != ESP_OK);
    for (int i = 0; i < 10000; i++) {
        char first[sizeof(PPC_COINBASE_1)], second[sizeof(PPC_COINBASE_2)];
        strcpy(first, PPC_COINBASE_1); strcpy(second, PPC_COINBASE_2);
        char *part = i & 1 ? first : second;
        size_t position = (size_t)rand() % strlen(part);
        part[position] = "0123456789abcdef"[rand() % 16];
        if (decode(first, second, "000000000000", 4, peercoin_user, true, &result) != ESP_OK) {
            assert(result.block_height == 0 && result.output_count == 0);
        }
        free(result.scriptsig);
    }
}

int main(void) {
    test_compactsize();
    test_bitcoin();
    test_height_without_chain();
    test_peercoin();
    test_account_names();
    test_litecoin_cash();
    test_bdlxs();
    test_digibyte();
    test_bcmonster_networks();
    test_addresses_and_output_limit();
    test_p2pk_addresses();
    test_truncation_and_mutation();
#ifdef COINBASE_COMPARE_RUST
    puts("C/Rust parity: status, height, tag, currency, all displayed outputs and total/user amounts match.");
#endif
    puts("Coinbase decoder passed: Bitcoin, Peercoin v1/v3, BCMonster networks and addresses, output cap, truncations and 10000 mutations (ASan/UBSan).");
    return 0;
}
