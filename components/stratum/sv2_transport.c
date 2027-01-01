#include "sv2_transport.h"

#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "bitcoin_hash.h"
#include "esp_transport_tcp.h"
#include "libbase58.h"
#include "sv2_noise.h"
#include "sv2_protocol.h"
#include "utils.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#define MAX_PAYLOAD 65536 // A coinbase that pays hundreds of miners exceeds 16 KiB
#define MAX_FRAME 700 // Longest message that we send: a user name of 255 bytes and fixed fields
#define KNOWN_JOBS 32
#define FUTURE_JOBS 4
#define WAITING_SHARES 64
#define VERSION_MASK 0x1fffe000u // BIP 320
#define CLOSE_CHANNEL 0x18
#define SET_EXTRANONCE_PREFIX 0x19
#define RECONNECT 0x25

static const char *TAG = "sv2";

typedef struct {
    esp_transport_handle_t tcp;
    sv2_noise_ctx_t *noise;
    pthread_mutex_t lock; // Shares may be sent by another task than the reader
    uint8_t *payload;
    uint8_t key[32];
    bool has_key, bad_key;

    char *lines; // V1 lines that the caller has not read yet
    size_t size, used, taken;

    int subscribe_id, authorize_id;
    bool open;
    uint32_t channel;
    uint8_t extranonce_size;

    sv2_ext_job_t *future[FUTURE_JOBS];
    int next_future;
    struct { uint32_t id, version; bool used; } known[KNOWN_JOBS];
    int next_known;
    uint8_t previous[32];
    uint32_t bits;
    bool has_previous;

    uint32_t waiting[WAITING_SHARES]; // V1 ids without an answer. Zero: free
} sv2_transport_t;

// ---- V1 lines for the caller

static bool grow(sv2_transport_t *s, size_t extra)
{
    if (s->used + extra <= s->size) return true;
    size_t size = s->size ? s->size : 1024;
    while (size < s->used + extra) size *= 2;
    char *lines = realloc(s->lines, size);
    if (!lines) return false;
    s->lines = lines;
    s->size = size;
    return true;
}

static bool say(sv2_transport_t *s, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (length < 0 || !grow(s, length + 1)) return false;
    va_start(args, format);
    vsnprintf(s->lines + s->used, length + 1, format, args);
    va_end(args);
    s->used += length;
    return true;
}

static bool say_hex(sv2_transport_t *s, const uint8_t *data, size_t length)
{
    if (!grow(s, 2 * length + 1)) return false;
    for (size_t i = 0; i < length; i++) {
        s->lines[s->used++] = "0123456789abcdef"[data[i] >> 4];
        s->lines[s->used++] = "0123456789abcdef"[data[i] & 15];
    }
    return true;
}

static bool say_difficulty(sv2_transport_t *s, const uint8_t target[32])
{
    double value = 0;
    for (int i = 31; i >= 0; i--) value = value * 256 + target[i];
    if (value <= 0) return false;
    double difficulty = ldexp(65535, 208) / value;
    // The target was rounded down: the V1 code would round 2048.0000001 up to 2049
    if (fabs(difficulty - round(difficulty)) < 1e-6 * difficulty && difficulty >= 1) difficulty = round(difficulty);
    return say(s, "{\"id\":null,\"method\":\"mining.set_difficulty\",\"params\":[%.10g]}\n", difficulty);
}

static bool say_job(sv2_transport_t *s, const sv2_ext_job_t *job, uint32_t time, bool clean)
{
    uint8_t previous[32]; // V1 reverses each group of 4 bytes
    for (int i = 0; i < 32; i++) previous[i] = s->previous[(i & ~3) + 3 - (i & 3)];
    bool ok = say(s, "{\"id\":null,\"method\":\"mining.notify\",\"params\":[\"%" PRIu32 "\",\"", job->job_id) &&
              say_hex(s, previous, 32) && say(s, "\",\"") &&
              say_hex(s, job->coinbase_prefix, job->coinbase_prefix_len) && say(s, "\",\"") &&
              say_hex(s, job->coinbase_suffix, job->coinbase_suffix_len) && say(s, "\",[");
    for (int i = 0; ok && i < job->merkle_path_count; i++) {
        ok = say(s, i ? ",\"" : "\"") && say_hex(s, job->merkle_path[i], 32) && say(s, "\"");
    }
    ok = ok && say(s, "],\"%08" PRIx32 "\",\"%08" PRIx32 "\",\"%08" PRIx32 "\",%s]}\n", job->version, s->bits, time,
                   clean ? "true" : "false");
    s->known[s->next_known].id = job->job_id;
    s->known[s->next_known].version = job->version;
    s->known[s->next_known].used = true;
    s->next_known = (s->next_known + 1) % KNOWN_JOBS;
    return ok;
}

// ---- V2 on the network

static bool send_frame(sv2_transport_t *s, const uint8_t *frame, int length)
{
    return length > 0 && sv2_noise_send(s->noise, s->tcp, frame, length) >= 0;
}

static bool receive(sv2_transport_t *s, sv2_frame_header_t *header, int *length)
{
    uint8_t raw[SV2_FRAME_HEADER_SIZE];
    if (sv2_noise_recv(s->noise, s->tcp, raw, s->payload, MAX_PAYLOAD, length) != 0) return false;
    return sv2_parse_frame_header(raw, header) == 0;
}

static void copy_reason(char out[64], const uint8_t *payload, int length, int position)
{
    out[0] = '\0';
    if (position >= length) return;
    int size = payload[position++];
    int kept = 0;
    // It goes into a JSON string
    for (int i = 0; i < size && position + i < length && kept < 63; i++) {
        uint8_t c = payload[position + i];
        if (c >= ' ' && c < 127 && c != '"' && c != '\\') out[kept++] = c;
    }
    out[kept] = '\0';
}

static bool answer(sv2_transport_t *s, uint32_t id, const char *error)
{
    if (!error) return say(s, "{\"id\":%" PRIu32 ",\"result\":true,\"error\":null}\n", id);
    return say(s, "{\"id\":%" PRIu32 ",\"result\":false,\"error\":[20,\"%s\",null]}\n", id, error[0] ? error : "refused");
}

static bool channel_open(sv2_transport_t *s, int length)
{
    uint32_t request, group;
    uint16_t size;
    uint8_t target[32], prefix[32], prefix_length;
    if (s->open || sv2_parse_open_extended_channel_success(s->payload, length, &request, &s->channel, target, &size, prefix,
                                                &prefix_length, &group) != 0 || size > 32) return false;
    s->extranonce_size = size;
    s->open = true;
    bool ok = say(s, "{\"id\":%d,\"result\":[[],\"", s->subscribe_id) && say_hex(s, prefix, prefix_length) &&
              say(s, "\",%d],\"error\":null}\n", size);
    return ok && answer(s, s->authorize_id, NULL) && say_difficulty(s, target);
}

static bool new_job(sv2_transport_t *s, int length)
{
    // The time is optional: without it the job waits for its block
    bool now = length > 8 && s->payload[8] == 1;
    uint32_t channel;
    sv2_ext_job_t *job = sv2_parse_new_extended_mining_job(s->payload, length, &channel);
    if (!job) return false;
    if (now) {
        bool ok = !s->has_previous || say_job(s, job, job->ntime, false);
        sv2_ext_job_free(job);
        return ok;
    }
    sv2_ext_job_free(s->future[s->next_future]);
    s->future[s->next_future] = job;
    s->next_future = (s->next_future + 1) % FUTURE_JOBS;
    return true;
}

static bool new_block(sv2_transport_t *s, int length)
{
    uint32_t channel, id, time;
    if (sv2_parse_set_new_prev_hash(s->payload, length, &channel, &id, s->previous, &time, &s->bits) != 0) return false;
    s->has_previous = true;
    bool ok = true, found = false;
    for (int i = 0; i < FUTURE_JOBS; i++) {
        if (s->future[i] && s->future[i]->job_id == id && !found) {
            found = true;
            ok = say_job(s, s->future[i], time, true);
        }
        sv2_ext_job_free(s->future[i]);
        s->future[i] = NULL;
    }
    if (!found) ESP_LOGW(TAG, "No job %" PRIu32 " for this block", id);
    return ok && found;
}

static bool shares_accepted(sv2_transport_t *s, int length)
{
    uint32_t channel, last, count;
    if (sv2_parse_submit_shares_success(s->payload, length, &channel, &last, &count) != 0) return false;
    // One answer may accept several shares, up to this one
    for (int i = 0; i < WAITING_SHARES; i++) {
        if (s->waiting[i] && s->waiting[i] <= last) {
            if (!answer(s, s->waiting[i], NULL)) return false;
            s->waiting[i] = 0;
        }
    }
    return true;
}

static bool share_refused(sv2_transport_t *s, int length)
{
    if (length < 9) return false;
    uint32_t id = s->payload[4] | s->payload[5] << 8 | s->payload[6] << 16 | (uint32_t)s->payload[7] << 24;
    char reason[64];
    copy_reason(reason, s->payload, length, 8);
    for (int i = 0; i < WAITING_SHARES; i++) {
        if (s->waiting[i] && s->waiting[i] == id) {
            s->waiting[i] = 0;
            return answer(s, id, reason);
        }
    }
    return true;
}

static bool handle(sv2_transport_t *s, const sv2_frame_header_t *header, int length)
{
    switch (header->msg_type) {
        case SV2_MSG_OPEN_EXTENDED_MINING_CHANNEL_SUCCESS: return channel_open(s, length);
        case SV2_MSG_OPEN_MINING_CHANNEL_ERROR: {
            char reason[64];
            copy_reason(reason, s->payload, length, 4);
            ESP_LOGE(TAG, "The pool refused the channel: %s", reason);
            return answer(s, s->authorize_id, reason);
        }
        case SV2_MSG_NEW_EXTENDED_MINING_JOB: return new_job(s, length);
        case SV2_MSG_SET_NEW_PREV_HASH: return new_block(s, length);
        case SV2_MSG_SUBMIT_SHARES_SUCCESS: return shares_accepted(s, length);
        case SV2_MSG_SUBMIT_SHARES_ERROR: return share_refused(s, length);
        case SV2_MSG_SET_TARGET: {
            uint32_t channel;
            uint8_t target[32];
            return sv2_parse_set_target(s->payload, length, &channel, target) == 0 && say_difficulty(s, target);
        }
        case SET_EXTRANONCE_PREFIX: {
            if (length < 5 || s->payload[4] > 32 || 5 + s->payload[4] > length) return false;
            return say(s, "{\"id\":null,\"method\":\"mining.set_extranonce\",\"params\":[\"") &&
                   say_hex(s, s->payload + 5, s->payload[4]) && say(s, "\",%d]}\n", s->extranonce_size);
        }
        case CLOSE_CHANNEL:
        case RECONNECT:
            ESP_LOGW(TAG, "The pool closed the channel");
            return false;
        default:
            ESP_LOGD(TAG, "Message 0x%02x ignored", header->msg_type);
            return true;
    }
}

// ---- V1 lines from the caller

static bool open_channel(sv2_transport_t *s, const char *user, const char *password)
{
    // V2 has no password. A choice such as c=BXL,m=PPLNS follows the user name
    char identity[256];
    bool choice = strchr(password, '=') != NULL;
    int length = snprintf(identity, sizeof(identity), "%s%s%s", user, choice ? "/" : "", choice ? password : "");
    if (length < 0 || length >= (int)sizeof(identity)) {
        ESP_LOGE(TAG, "User name and password are too long for Stratum V2");
        return false;
    }
    uint8_t frame[MAX_FRAME];
    return send_frame(s, frame, sv2_build_open_extended_mining_channel(frame, sizeof(frame), 1, identity, 1e12f, 2));
}

static bool hex_number(const cJSON *item, uint32_t *value)
{
    if (!cJSON_IsString(item)) return false;
    *value = strtoul(item->valuestring, NULL, 16);
    return true;
}

static bool submit(sv2_transport_t *s, uint32_t id, const cJSON *params)
{
    const cJSON *job = cJSON_GetArrayItem(params, 1), *extra = cJSON_GetArrayItem(params, 2);
    uint32_t time, nonce, rolled;
    if (!s->open || !id || !cJSON_IsString(job) || !cJSON_IsString(extra) || !hex_number(cJSON_GetArrayItem(params, 3), &time) ||
        !hex_number(cJSON_GetArrayItem(params, 4), &nonce) || !hex_number(cJSON_GetArrayItem(params, 5), &rolled)) return false;
    const uint32_t job_id = strtoul(job->valuestring, NULL, 10);
    int found = -1;
    for (int i = 0; i < KNOWN_JOBS; i++) {
        if (s->known[i].used && s->known[i].id == job_id) found = i;
    }
    uint8_t extranonce[32];
    if (strlen(extra->valuestring) != 2u * s->extranonce_size ||
        hex2bin(extra->valuestring, extranonce, s->extranonce_size) != s->extranonce_size) return false;
    if (found < 0) return answer(s, id, "stale-share");

    int place = -1;
    for (int i = 0; i < WAITING_SHARES; i++) {
        if (!s->waiting[i]) place = i;
    }
    if (place < 0) return false; // The pool stopped answering
    uint8_t frame[MAX_FRAME];
    const uint32_t version = (s->known[found].version & ~VERSION_MASK) | (rolled & VERSION_MASK);
    if (!send_frame(s, frame, sv2_build_submit_shares_extended(frame, sizeof(frame), s->channel, id, job_id, nonce, time,
                                                               version, extranonce, s->extranonce_size))) return false;
    s->waiting[place] = id;
    return true;
}

static bool request(sv2_transport_t *s, const cJSON *json)
{
    const cJSON *id = cJSON_GetObjectItem(json, "id"), *method = cJSON_GetObjectItem(json, "method");
    const cJSON *params = cJSON_GetObjectItem(json, "params");
    if (!cJSON_IsNumber(id) || !cJSON_IsString(method)) return false;
    if (strcmp(method->valuestring, "mining.submit") == 0) return submit(s, id->valueint, params);
    if (strcmp(method->valuestring, "mining.configure") == 0) {
        return say(s, "{\"id\":%d,\"result\":{\"version-rolling\":true,\"version-rolling.mask\":\"%08" PRIx32 "\"},"
                      "\"error\":null}\n", id->valueint, (uint32_t)VERSION_MASK);
    }
    if (strcmp(method->valuestring, "mining.subscribe") == 0) {
        s->subscribe_id = id->valueint; // Answered when the channel is open
        return true;
    }
    if (strcmp(method->valuestring, "mining.authorize") == 0) {
        const cJSON *user = cJSON_GetArrayItem(params, 0), *password = cJSON_GetArrayItem(params, 1);
        s->authorize_id = id->valueint;
        return cJSON_IsString(user) && cJSON_IsString(password) && open_channel(s, user->valuestring, password->valuestring);
    }
    return true; // suggest_difficulty, extranonce.subscribe: V2 has no such request
}

// ---- The transport

static void disconnect(sv2_transport_t *s)
{
    sv2_noise_destroy(s->noise);
    s->noise = NULL;
    for (int i = 0; i < FUTURE_JOBS; i++) {
        sv2_ext_job_free(s->future[i]);
        s->future[i] = NULL;
    }
    memset(s->known, 0, sizeof(s->known));
    memset(s->waiting, 0, sizeof(s->waiting));
    s->used = s->taken = 0;
    s->open = s->has_previous = false;
}

static int sv2_connect(esp_transport_handle_t transport, const char *host, int port, int timeout_ms)
{
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    if (s->bad_key) {
        ESP_LOGE(TAG, "The pool key is not valid");
        return -1;
    }
    disconnect(s);
    if (esp_transport_connect(s->tcp, host, port, timeout_ms) != 0) return -1;
    if (!s->has_key) ESP_LOGW(TAG, "No pool key: the pool is not verified");
    uint8_t frame[MAX_FRAME];
    sv2_frame_header_t header;
    int length;
    s->noise = sv2_noise_create();
    if (s->noise && sv2_noise_handshake(s->noise, s->tcp, s->has_key ? s->key : NULL) == 0 &&
        send_frame(s, frame, sv2_build_setup_connection(frame, sizeof(frame), host, port, "bitaxe", "",
                                                        esp_app_get_description()->version, "", 0)) &&
        receive(s, &header, &length)) {
        uint16_t version;
        uint32_t flags;
        if (header.msg_type == SV2_MSG_SETUP_CONNECTION_SUCCESS &&
            sv2_parse_setup_connection_success(s->payload, length, &version, &flags) == 0 && version == 2) {
            ESP_LOGI(TAG, "Encrypted Stratum V2 connection%s", s->has_key ? ", pool verified" : "");
#ifdef ESP_PLATFORM
            ESP_LOGI(TAG, "Stack never used: %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
            return 0;
        }
        ESP_LOGE(TAG, "The pool refused the connection (message 0x%02x)", header.msg_type);
    }
    disconnect(s);
    esp_transport_close(s->tcp);
    return -1;
}

static int sv2_read(esp_transport_handle_t transport, char *buffer, int size, int timeout_ms)
{
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    if (!s->noise) return -1;
    pthread_mutex_lock(&s->lock);
    bool empty = s->taken == s->used;
    pthread_mutex_unlock(&s->lock);
    if (empty) {
        int ready = esp_transport_poll_read(s->tcp, timeout_ms);
        if (ready <= 0) return ready;
        sv2_frame_header_t header;
        int length;
        if (!receive(s, &header, &length)) return -1;
        pthread_mutex_lock(&s->lock);
        bool ok = handle(s, &header, length);
        pthread_mutex_unlock(&s->lock);
        if (!ok) {
            ESP_LOGE(TAG, "Message 0x%02x not understood or refused", header.msg_type);
            return -1;
        }
    }
    pthread_mutex_lock(&s->lock);
    int count = s->used - s->taken < (size_t)size ? (int)(s->used - s->taken) : size;
    if (count) memcpy(buffer, s->lines + s->taken, count);
    s->taken += count;
    if (s->taken == s->used) s->used = s->taken = 0;
    pthread_mutex_unlock(&s->lock);
    return count;
}

// Always one whole line: that is how the V1 code writes.
static int sv2_write(esp_transport_handle_t transport, const char *buffer, int size, int timeout_ms)
{
    (void)timeout_ms;
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    if (!s->noise || size < 2 || buffer[size - 1] != '\n') return -1;
    cJSON *json = cJSON_ParseWithLength(buffer, size - 1);
    if (!json) return -1;
    pthread_mutex_lock(&s->lock);
    bool ok = request(s, json);
    pthread_mutex_unlock(&s->lock);
    cJSON_Delete(json);
    return ok ? size : -1;
}

static int sv2_poll_read(esp_transport_handle_t transport, int timeout_ms)
{
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    return s->taken < s->used ? 1 : esp_transport_poll_read(s->tcp, timeout_ms);
}

static int sv2_poll_write(esp_transport_handle_t transport, int timeout_ms)
{
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    return esp_transport_poll_write(s->tcp, timeout_ms);
}

static int sv2_close(esp_transport_handle_t transport)
{
    // The keys are freed by the next connection or by destroy: a reader may still use them
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    return esp_transport_close(s->tcp);
}

static int sv2_destroy(esp_transport_handle_t transport)
{
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    disconnect(s);
    if (s->tcp) esp_transport_destroy(s->tcp);
    pthread_mutex_destroy(&s->lock);
    free(s->lines);
    free(s->payload);
    free(s);
    return 0;
}

int sv2_transport_get_socket(esp_transport_handle_t transport)
{
    sv2_transport_t *s = esp_transport_get_context_data(transport);
    return esp_transport_get_socket(s->tcp);
}

// Base58 of a version (1, 0), the key and a checksum of 4 bytes.
static bool read_key(const char *text, uint8_t key[32])
{
    uint8_t raw[38], first[32], check[32];
    size_t size = sizeof(raw);
    if (!b58tobin(raw, &size, text, 0) || size != sizeof(raw) || raw[0] != 1 || raw[1] != 0) return false;
    sha256_digest(raw, 34, first);
    sha256_digest(first, 32, check);
    if (memcmp(check, raw + 34, 4) != 0) return false;
    memcpy(key, raw + 2, 32);
    return true;
}

esp_transport_handle_t sv2_transport_init(const char *authority_key)
{
    sv2_transport_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    pthread_mutex_init(&s->lock, NULL);
#ifdef ESP_PLATFORM
    s->payload = heap_caps_malloc(MAX_PAYLOAD, MALLOC_CAP_SPIRAM);
    if (!s->payload)
#endif
        s->payload = malloc(MAX_PAYLOAD);
    s->tcp = esp_transport_tcp_init();
    esp_transport_handle_t transport = s->payload && s->tcp ? esp_transport_init() : NULL;
    if (!transport) {
        if (s->tcp) esp_transport_destroy(s->tcp);
        pthread_mutex_destroy(&s->lock);
        free(s->payload);
        free(s);
        return NULL;
    }
    s->has_key = authority_key && authority_key[0];
    s->bad_key = s->has_key && !read_key(authority_key, s->key);
    esp_transport_set_context_data(transport, s);
    esp_transport_set_func(transport, sv2_connect, sv2_read, sv2_write, sv2_close, sv2_poll_read, sv2_poll_write, sv2_destroy);
    return transport;
}
