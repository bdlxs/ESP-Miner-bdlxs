// The firmware's V1 code over its Stratum V2 transport, against a real V2 server.
#include <arpa/inet.h>
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "stratum_api.h"
#include "sv2_transport.h"
#include "esp_app_desc.h"
#include "psa/crypto.h"

void cleanup_stratum_buffer(void);

struct esp_transport { void *data; int fd; connect_func c; io_read_func r; io_func w; trans_func close, destroy; poll_func pr, pw; };
esp_transport_handle_t esp_transport_init(void) { esp_transport_handle_t t = calloc(1, sizeof(*t)); t->fd = -1; return t; }
void *esp_transport_get_context_data(esp_transport_handle_t t) { return t->data; }
int esp_transport_set_context_data(esp_transport_handle_t t, void *d) { t->data = d; return 0; }
int esp_transport_set_func(esp_transport_handle_t t, connect_func c, io_read_func r, io_func w, trans_func close, poll_func pr, poll_func pw, trans_func d)
{ t->c = c; t->r = r; t->w = w; t->close = close; t->pr = pr; t->pw = pw; t->destroy = d; return 0; }
static int tcp_connect(esp_transport_handle_t t, const char *h, int port, int ms) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
    inet_pton(AF_INET, h, &a.sin_addr); t->fd = socket(AF_INET, SOCK_STREAM, 0);
    return connect(t->fd, (void *)&a, sizeof(a)); }
static int tcp_poll(esp_transport_handle_t t, int ms) { struct pollfd p = {t->fd, POLLIN, 0}; return poll(&p, 1, ms); }
static int tcp_read(esp_transport_handle_t t, char *b, int n, int ms) { int p = tcp_poll(t, ms); if (p <= 0) return p;
    if (n > 37) n = 37; // Small pieces, like a slow network
    int r = read(t->fd, b, n); return r ? r : -1; }
static int tcp_write(esp_transport_handle_t t, const char *b, int n, int ms) { return send(t->fd, b, n, MSG_NOSIGNAL); }
static int tcp_close(esp_transport_handle_t t) { if (t->fd >= 0) close(t->fd); t->fd = -1; return 0; }
esp_transport_handle_t esp_transport_tcp_init(void) { esp_transport_handle_t t = esp_transport_init();
    esp_transport_set_func(t, tcp_connect, tcp_read, tcp_write, tcp_close, tcp_poll, tcp_poll, NULL); return t; }
int esp_transport_connect(esp_transport_handle_t t, const char *h, int p, int ms) { return t->c(t, h, p, ms); }
int esp_transport_read(esp_transport_handle_t t, char *b, int n, int ms) { return t->r(t, b, n, ms); }
int esp_transport_write(esp_transport_handle_t t, const char *b, int n, int ms) { return t->w(t, b, n, ms); }
int esp_transport_close(esp_transport_handle_t t) { return t->close(t); }
int esp_transport_destroy(esp_transport_handle_t t) { t->close(t); if (t->destroy) t->destroy(t); free(t); return 0; }
int esp_transport_poll_read(esp_transport_handle_t t, int ms) { return t->pr(t, ms); }
int esp_transport_poll_write(esp_transport_handle_t t, int ms) { return t->pw(t, ms); }
int esp_transport_get_socket(esp_transport_handle_t t) { return t->fd; }
esp_transport_handle_t esp_transport_ssl_init(void) { return NULL; }
void esp_transport_ssl_crt_bundle_attach(esp_transport_handle_t t, void (*f)(void)) {}
void esp_transport_ssl_set_cert_data(esp_transport_handle_t t, const char *c, int n) {}
void esp_crt_bundle_attach(void) {}
void esp_fill_random(void *b, size_t n) { assert(getrandom(b, n, 0) == (ssize_t)n); }
int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t d = {"test"}; return &d; }

int main(int argc, char **argv)
{
    assert(argc == 5); psa_crypto_init();
    esp_transport_handle_t t = STRATUM_V1_transport_init(STRATUM_V2, argv[2]);
    assert(t && STRATUM_V1_transport_get_socket(t, STRATUM_V2) == -1);
    for (int session = 0; session < 2; session++) { // The second one reuses the transport
        if (STRATUM_V1_transport_get_socket(t, STRATUM_V2) >= 0) esp_transport_close(t);
        if (esp_transport_connect(t, "127.0.0.1", atoi(argv[1]), 5000)) { puts("connect=refused"); esp_transport_destroy(t); return 0; }
        assert(STRATUM_V1_transport_get_socket(t, STRATUM_V2) >= 0);
        uint32_t mask = 0, difficulty = 0; int extra = -1, jobs = 0, answers = 0, idle = 0;
        STRATUM_V1_initialize_buffer();
        assert(STRATUM_V1_configure_version_rolling(t, 1, &mask) > 0 && STRATUM_V1_subscribe(t, 2, "BM1370") > 0 &&
               STRATUM_V1_authorize(t, 3, argv[3], argv[4]) > 0 && STRATUM_V1_suggest_difficulty(t, 4, 2048) > 0 &&
               STRATUM_V1_extranonce_subscribe(t, 5) > 0);
        StratumApiV1Message m = {};
        while (answers < 4) {
            char *line;
            stratum_read_result r = STRATUM_V1_read_step(t, 200, &line);
            if (r == STRATUM_READ_ERROR) { puts("read=error"); break; }
            if (r != STRATUM_READ_LINE) { assert(++idle < 3000); continue; }
            STRATUM_V1_parse(&m, line); free(line);
            if (m.method == STRATUM_RESULT_VERSION_MASK) mask = m.version_mask;
            else if (m.method == STRATUM_RESULT_SUBSCRIBE) { extra = m.extranonce_2_len; printf("prefix=%s\n", m.extranonce_str); free(m.extranonce_str); }
            else if (m.method == STRATUM_RESULT_SETUP) { printf("setup%d=%s\n", (int)m.message_id, m.response_success ? "ok" : m.error_str); if (!m.response_success) break; }
            else if (m.method == MINING_SET_DIFFICULTY) { difficulty = m.new_difficulty; printf("difficulty=%u\n", difficulty); }
            else if (m.method == MINING_NOTIFY) {
                mining_notify *n = m.mining_notification;
                printf("job=%s,%s,%s,%08x,%08x,%08x,%d,", n->prev_block_hash, n->coinbase_1, n->coinbase_2, n->version, n->target, n->ntime, n->clean_jobs);
                for (size_t i = 0; i < 32 * n->n_merkle_branches; i++) printf("%02x", n->merkle_branches[i]);
                puts("");
                assert(mask == 0x1fffe000 && extra == 4 && difficulty);
                assert(STRATUM_V1_submit_share(t, STRATUM_FIRST_SHARE_ID + jobs, argv[3], n->job_id, "a1b2c3d4", n->ntime + 1, 0x12345678 + jobs, 0x2000) > 0);
                if (jobs == 0) assert(STRATUM_V1_submit_share(t, STRATUM_FIRST_SHARE_ID + 100, argv[3], "999", "a1b2c3d4", n->ntime, 1, 0) > 0);
                jobs++;
                STRATUM_V1_free_mining_notify(n);
            } else if (m.method == STRATUM_RESULT) { answers++; printf("share%d=%s\n", (int)m.message_id - STRATUM_FIRST_SHARE_ID, m.response_success ? "accepted" : m.error_str); }
        }
        free(m.error_str); fflush(stdout);
    }
    cleanup_stratum_buffer(); esp_transport_destroy(t);
}
