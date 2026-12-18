#include "www_image.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

typedef int esp_err_t, wifi_mode_t, httpd_err_code_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_INVALID_CRC = -2, ESP_ERR_NO_MEM = -3,
       WIFI_MODE_STA = 1, HTTPD_401_UNAUTHORIZED = 401, HTTPD_400_BAD_REQUEST = 400, HTTPD_500_INTERNAL_SERVER_ERROR = 500,
       SIZE = 3145728 };
typedef struct { size_t size; } esp_partition_t;
typedef struct { size_t content_len; } httpd_req_t;
typedef struct {
    bool is_firmware_update;
    char axeOSVersion[64], firmware_update_status[20], firmware_update_filename[20];
} SystemModule;
static struct { SystemModule SYSTEM_MODULE; } state, *GLOBAL_STATE = &state;
static const esp_partition_t simulated_partition = {SIZE};
static uint8_t input[SIZE], flash[SIZE];
static bool mounted = true, web_ready = true;
static size_t received, limit, verified, erases;
static int response;
static enum { OK, NO_RAM, UNMOUNT_ERROR, WRITE_ERROR, CORRUPT, MOUNT_ERROR } fault;
#define MIN(x,y) ((x)<(y)?(x):(y))
#define ESP_LOGE(...) ((void)0)
#define is_network_allowed(req) ESP_OK
#define esp_wifi_get_mode(mode) (*(mode) = WIFI_MODE_STA, ESP_OK)
#define esp_partition_find_first(...) (&simulated_partition)
#define heap_caps_malloc(size,caps) (fault == NO_RAM ? NULL : malloc(size))
#define esp_spiffs_mounted(label) mounted
#define httpd_resp_send_err(req,code,text) (response = (code))
#define httpd_resp_send_500(req) (response = 500)
#define httpd_resp_set_type(req,type) ((void)0)
#define httpd_resp_sendstr(req,text) (response = 200, ESP_OK)

static int httpd_req_recv(httpd_req_t *req, char *buf, size_t n)
{
    assert(n <= req->content_len - received);
    n = MIN(n, limit - received);
    if (n > 997) n = 997;
    memcpy(buf, input + received, n);
    received += n;
    return (int)n;
}
static int esp_vfs_spiffs_unregister(const char *label)
{
    assert(!label && mounted && received == SIZE);
    if (fault == UNMOUNT_ERROR) return ESP_FAIL;
    mounted = false;
    return ESP_OK;
}
static int esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t n)
{
    assert(!mounted && !web_ready && !off && n == p->size && received == SIZE);
    erases++;
    memset(flash, 0xff, n);
    return ESP_OK;
}
static int esp_partition_write(const esp_partition_t *p, size_t off, const void *buf, size_t n)
{
    assert(!mounted && off + n <= p->size);
    if (fault == WRITE_ERROR) return ESP_FAIL;
    memcpy(flash + off, buf, n);
    return ESP_OK;
}
static int esp_partition_read(const esp_partition_t *p, size_t off, void *buf, size_t n)
{
    assert(!mounted && off == verified && off + n <= p->size);
    memcpy(buf, flash + off, n);
    if (fault == CORRUPT && off == 4096) ((uint8_t *)buf)[0] ^= 1;
    verified += n;
    return ESP_OK;
}
static bool mount_web(void)
{
    assert(!mounted && verified == SIZE && !memcmp(input, flash, SIZE));
    mounted = web_ready = fault != MOUNT_ERROR;
    return web_ready;
}
#include "handler.h"

static void upload(size_t size, size_t available, int expected)
{
    httpd_req_t req = {size};
    limit = available;
    response = received = verified = 0;
    int result = POST_WWW_update(&req);
    assert(response == expected && (result == ESP_OK) == (expected == 200));
    assert(!state.SYSTEM_MODULE.is_firmware_update);
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(input, 1, SIZE, f) == SIZE && fgetc(f) == EOF);
    fclose(f);
    assert(www_image_valid(input, SIZE));
    upload(SIZE - 1, SIZE - 1, 400);
    upload(SIZE, SIZE - 1, 500);
    input[SIZE - 4096 + 252] ^= 1;
    upload(SIZE, SIZE, 400);
    input[SIZE - 4096 + 252] ^= 1;
    fault = NO_RAM;
    upload(SIZE, SIZE, 500);
    fault = UNMOUNT_ERROR;
    upload(SIZE, SIZE, 500);
    assert(!erases && mounted && web_ready);
    fault = OK;
    upload(SIZE, SIZE, 200);
    assert(erases == 1 && mounted && web_ready);
    for (fault = WRITE_ERROR; fault <= MOUNT_ERROR; fault++) {
        upload(SIZE, SIZE, 500);
        assert(!mounted && !web_ready);
    }
    fault = OK;
    upload(SIZE, SIZE, 200);
    assert(mounted && web_ready);
    puts("PASS: staged WWW upload, invalid input, disconnect, OOM, unmount, write, readback, mount and recovery");
}
