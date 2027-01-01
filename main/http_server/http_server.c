#include <pthread.h>
#include <fcntl.h>
#include <string.h>
#include <limits.h>
#include <inttypes.h>
#include <math.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <esp_heap_caps.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_vfs.h"

#include "dns_server.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_wifi.h"
#include "lwip/err.h"
#include "lwip/inet.h"
#include "lwip/lwip_napt.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"

#include "cJSON.h"
#include "global_state.h"
#include "nvs_config.h"
#include "vcore.h"
#include "asic_limits.h"
#include "thermal_limits.h"
#include "connect.h"
#include "asic.h"
#include "TPS546.h"
#include "statistics_task.h"
#include "statistics_json.h"
#include "theme_api.h"  // Add theme API include
#include "axe-os/api/system/asic_settings.h"
#include "display.h"
#include "http_server.h"
#include "system.h"
#include "websocket.h"
#include "www_image.h"
#include "miner_diagnostics.h"
#include "stratum_task.h"

static const char * TAG = "http_server";
static const char * CORS_TAG = "CORS";

static int system_info_prebuffer_len = 256;
static int system_wifi_scan_prebuffer_len = 256;
static int api_common_prebuffer_len = 256;

static GlobalState * GLOBAL_STATE;
static httpd_handle_t server = NULL;

esp_err_t HTTP_send_json(httpd_req_t * req, const cJSON * item, int * prebuffer_len)
{
    const char * response = cJSON_PrintBuffered(item, *prebuffer_len, false);
    if (!response) return httpd_resp_send_500(req);
    int len = strlen(response);
    esp_err_t res = httpd_resp_send(req, response, len);
    if (len > *prebuffer_len) *prebuffer_len = len * 1.2;
    free((void *)response);
    return res;
}

static const double FACTOR = 10000000.0;

cJSON* cJSON_AddFloatToObject(cJSON * const object, const char * const name, const float number) {
    double d_value = round((double)number * FACTOR) / FACTOR;
    return cJSON_AddNumberToObject(object, name, d_value);
}

cJSON* cJSON_CreateFloat(float number) {
    double d_value = round((double)number * FACTOR) / FACTOR;
    return cJSON_CreateNumber(d_value);
}

/* Handler for WiFi scan endpoint */
static esp_err_t GET_wifi_scan(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    
    // Give some time for the connected flag to take effect
    vTaskDelay(100 / portTICK_PERIOD_MS);
    
    wifi_ap_record_simple_t ap_records[20];
    uint16_t ap_count = 0;

    esp_err_t err = wifi_scan(ap_records, &ap_count);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "WiFi scan failed");
        return ESP_OK;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON *networks = cJSON_CreateArray();

    for (int i = 0; i < ap_count; i++) {
        cJSON *network = cJSON_CreateObject();
        cJSON_AddStringToObject(network, "ssid", (char *)ap_records[i].ssid);
        cJSON_AddNumberToObject(network, "rssi", ap_records[i].rssi);
        cJSON_AddNumberToObject(network, "authmode", ap_records[i].authmode);
        cJSON_AddItemToArray(networks, network);
    }

    cJSON_AddItemToObject(root, "networks", networks);

    esp_err_t res = HTTP_send_json(req, root, &system_wifi_scan_prebuffer_len);

    cJSON_Delete(root);

    return res;
}


#define REST_CHECK(a, str, goto_tag, ...)                                                                                          \
    do {                                                                                                                           \
        if (!(a)) {                                                                                                                \
            ESP_LOGE(TAG, "%s(%d): " str, __FUNCTION__, __LINE__, ##__VA_ARGS__);                                                  \
            goto goto_tag;                                                                                                         \
        }                                                                                                                          \
    } while (0)

#define FILE_PATH_MAX (ESP_VFS_PATH_MAX + 128)
#define SCRATCH_BUFSIZE (10240)
#define MESSAGE_QUEUE_SIZE (128)

typedef struct rest_server_context
{
    char base_path[ESP_VFS_PATH_MAX + 1];
    char scratch[SCRATCH_BUFSIZE];
} rest_server_context_t;

#define CHECK_FILE_EXTENSION(filename, ext) \
    (strlen(filename) >= strlen(ext) && strcasecmp(&filename[strlen(filename) - strlen(ext)], ext) == 0)

static esp_err_t ip_in_private_range(uint32_t address) {
    uint32_t ip_address = ntohl(address);

    // 10.0.0.0 - 10.255.255.255 (Class A)
    if ((ip_address >= 0x0A000000) && (ip_address <= 0x0AFFFFFF)) {
        return ESP_OK;
    }

    // 172.16.0.0 - 172.31.255.255 (Class B)
    if ((ip_address >= 0xAC100000) && (ip_address <= 0xAC1FFFFF)) {
        return ESP_OK;
    }

    // 192.168.0.0 - 192.168.255.255 (Class C)
    if ((ip_address >= 0xC0A80000) && (ip_address <= 0xC0A8FFFF)) {
        return ESP_OK;
    }

    return ESP_FAIL;
}

static uint32_t extract_origin_ip_addr(char *origin)
{
    char ip_str[16];
    uint32_t origin_ip_addr = 0;

    // Find the start of the IP address in the Origin header
    const char *prefix = "http://";
    char *ip_start = strstr(origin, prefix);
    if (ip_start) {
        ip_start += strlen(prefix); // Move past "http://"

        // Extract the IP address portion (up to the next '/')
        char *ip_end = strchr(ip_start, '/');
        size_t ip_len = ip_end ? (size_t)(ip_end - ip_start) : strlen(ip_start);
        if (ip_len < sizeof(ip_str)) {
            strncpy(ip_str, ip_start, ip_len);
            ip_str[ip_len] = '\0'; // Null-terminate the string

            // Convert the IP address string to uint32_t
            origin_ip_addr = inet_addr(ip_str);
            if (origin_ip_addr == INADDR_NONE) {
                ESP_LOGW(CORS_TAG, "Invalid IP address: %s", ip_str);
            } else {
                ESP_LOGD(CORS_TAG, "Extracted IP address %lu", origin_ip_addr);
            }
        } else {
            ESP_LOGW(CORS_TAG, "IP address string is too long: %s", ip_start);
        }
    }

    return origin_ip_addr;
}

esp_err_t is_network_allowed(httpd_req_t * req)
{
    if (GLOBAL_STATE->SYSTEM_MODULE.ap_enabled == true) {
        ESP_LOGI(CORS_TAG, "Device in AP mode. Allowing CORS.");
        return ESP_OK;
    }

    int sockfd = httpd_req_to_sockfd(req);
    char ipstr[INET6_ADDRSTRLEN];
    struct sockaddr_in6 addr;   // esp_http_server uses IPv6 addressing
    socklen_t addr_size = sizeof(addr);

    if (getpeername(sockfd, (struct sockaddr *)&addr, &addr_size) < 0) {
        ESP_LOGE(CORS_TAG, "Error getting client IP");
        return ESP_FAIL;
    }

    uint32_t request_ip_addr = addr.sin6_addr.un.u32_addr[3];

    // // Convert to IPv6 string
    // inet_ntop(AF_INET, &addr.sin6_addr, ipstr, sizeof(ipstr));

    // Convert to IPv4 string
    inet_ntop(AF_INET, &request_ip_addr, ipstr, sizeof(ipstr));

    // Attempt to get the Origin header.
    char origin[128];
    uint32_t origin_ip_addr;
    if (httpd_req_get_hdr_value_len(req, "Origin") >= sizeof(origin)) return ESP_FAIL;
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) == ESP_OK) {
        ESP_LOGD(CORS_TAG, "Origin header: %s", origin);
        origin_ip_addr = extract_origin_ip_addr(origin);
    } else {
        ESP_LOGD(CORS_TAG, "No origin header found.");
        origin_ip_addr = request_ip_addr;
    }

    if (ip_in_private_range(origin_ip_addr) == ESP_OK && ip_in_private_range(request_ip_addr) == ESP_OK) {
        return ESP_OK;
    }

    ESP_LOGI(CORS_TAG, "Client is NOT in the private ip ranges or same range as server.");
    return ESP_FAIL;
}

esp_err_t init_fs(void)
{
    esp_vfs_spiffs_conf_t conf = {.base_path = "", .partition_label = NULL, .max_files = 5, .format_if_mount_failed = false};
    esp_err_t ret = esp_vfs_spiffs_register(&conf);

    if (ret != ESP_OK) {
        if (ret == ESP_FAIL) {
            ESP_LOGE(TAG, "Failed to mount or format filesystem");
        } else if (ret == ESP_ERR_NOT_FOUND) {
            ESP_LOGE(TAG, "Failed to find SPIFFS partition");
        } else {
            ESP_LOGE(TAG, "Failed to initialize SPIFFS (%s)", esp_err_to_name(ret));
        }
        return ESP_FAIL;
    }

    size_t total = 0, used = 0;
    ret = esp_spiffs_info(NULL, &total, &used);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get SPIFFS partition information (%s)", esp_err_to_name(ret));
    } else {
        ESP_LOGI(TAG, "Partition size: total: %d, used: %d", total, used);
    }

    return ESP_OK;
}

static bool web_ready;

static bool mount_web(void)
{
    web_ready = false;
    if (init_fs() != ESP_OK) return false;
    FILE *index = fopen("/index.html.gz", "rb");
    bool gzip = index != NULL;
    if (!index) index = fopen("/index.html", "rb");
    if (index) {
        int first = fgetc(index);
        bool readable = gzip ? first == 0x1f && fgetc(index) == 0x8b : first != EOF;
        fclose(index);
        if (readable) web_ready = SYSTEM_refresh_web_version(GLOBAL_STATE);
    }
    if (!web_ready) esp_vfs_spiffs_unregister(NULL);
    return web_ready;
}

/* Function for stopping the webserver */
void stop_webserver(httpd_handle_t server)
{
    if (server) {
        /* Stop the httpd server */
        httpd_stop(server);
    }
}

/* Set HTTP response content type according to file extension */
static esp_err_t set_content_type_from_file(httpd_req_t * req, const char * filepath)
{
    const char * type = "text/plain";
    if (CHECK_FILE_EXTENSION(filepath, ".html")) {
        type = "text/html";
    } else if (CHECK_FILE_EXTENSION(filepath, ".js")) {
        type = "application/javascript";
    } else if (CHECK_FILE_EXTENSION(filepath, ".css")) {
        type = "text/css";
    } else if (CHECK_FILE_EXTENSION(filepath, ".png")) {
        type = "image/png";
    } else if (CHECK_FILE_EXTENSION(filepath, ".ico")) {
        type = "image/x-icon";
    } else if (CHECK_FILE_EXTENSION(filepath, ".svg")) {
        type = "image/svg+xml";
    } else if (CHECK_FILE_EXTENSION(filepath, ".pdf")) {
        type = "application/pdf";
    } else if (CHECK_FILE_EXTENSION(filepath, ".woff2")) {
        type = "font/woff2";
    }
    return httpd_resp_set_type(req, type);
}

esp_err_t set_cors_headers(httpd_req_t * req)
{
    esp_err_t err;

    err = httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    if (err != ESP_OK) {
        return ESP_FAIL;
    }

    err = httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS");
    if (err != ESP_OK) {
        return ESP_FAIL;
    }

    err = httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    if (err != ESP_OK) {
        return ESP_FAIL;
    }

    return ESP_OK;
}

/* Recovery handler */
static esp_err_t rest_recovery_handler(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    extern const unsigned char recovery_page_start[] asm("_binary_recovery_page_html_start");
    extern const unsigned char recovery_page_end[] asm("_binary_recovery_page_html_end");
    const size_t recovery_page_size = (recovery_page_end - recovery_page_start);
    httpd_resp_send_chunk(req, (const char*)recovery_page_start, recovery_page_size);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/* Send a 404 as JSON for unhandled api routes */
static esp_err_t rest_api_common_handler(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    httpd_resp_set_status(req, "404 Not Found");

    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    cJSON * root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "error", "unknown route");

    esp_err_t res = HTTP_send_json(req, root, &api_common_prebuffer_len);

    cJSON_Delete(root);

    return res;
}

static bool file_exists(const char *path) {
    struct stat buffer;
    return (stat(path, &buffer) == 0);
}

/* Send HTTP response with the contents of the requested file */
static esp_err_t rest_common_get_handler(httpd_req_t * req)
{
    if (!web_ready) return rest_recovery_handler(req);
    char filepath[FILE_PATH_MAX];
    char gz_file[FILE_PATH_MAX];
    uint8_t filePathLength = sizeof(filepath);

    rest_server_context_t * rest_context = (rest_server_context_t *) req->user_ctx;
    strlcpy(filepath, rest_context->base_path, filePathLength);
    if (req->uri[strlen(req->uri) - 1] == '/') {
        strlcat(filepath, "/index.html", filePathLength);
    } else {
        strlcat(filepath, req->uri, filePathLength);
    }
    set_content_type_from_file(req, filepath);

    strlcpy(gz_file, filepath, filePathLength);
    strlcat(gz_file, ".gz", filePathLength);

    bool serve_gz = file_exists(gz_file);
    const char *file_to_open = serve_gz ? gz_file : filepath;

    int fd = open(file_to_open, O_RDONLY, 0);
    if (fd == -1) {
        // Set status
        httpd_resp_set_status(req, "302 Temporary Redirect");
        // Redirect to the "/" root directory
        httpd_resp_set_hdr(req, "Location", "/");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        // iOS requires content in the response to detect a captive portal, simply redirecting is not sufficient.
        httpd_resp_send(req, "Redirect to the captive portal", HTTPD_RESP_USE_STRLEN);

        ESP_LOGI(TAG, "Redirecting to root");
        return ESP_OK;
    }
    // Re-fetch the entry document and version metadata after an OTA update.
    // Hashed JS/CSS assets can keep their long-lived cache entries.
    const char *base_name = strrchr(filepath, '/');
    if (CHECK_FILE_EXTENSION(filepath, ".html") ||
        (base_name && strcmp(base_name + 1, "version.txt") == 0)) {
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    } else {
        httpd_resp_set_hdr(req, "Cache-Control", "max-age=2592000");
    }

    if (serve_gz) {
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    }

    char * chunk = rest_context->scratch;
    ssize_t read_bytes;
    do {
        /* Read file in chunks into the scratch buffer */
        read_bytes = read(fd, chunk, SCRATCH_BUFSIZE);
        if (read_bytes == -1) {
            // Closing without the final chunk: the browser must not cache a cut file for 30 days.
            ESP_LOGE(TAG, "Failed to read file : %s", file_to_open);
            close(fd);
            return ESP_FAIL;
        } else if (read_bytes > 0) {
            /* Send the buffer contents as HTTP response chunk */
            if (httpd_resp_send_chunk(req, chunk, read_bytes) != ESP_OK) {
                close(fd);
                ESP_LOGE(TAG, "File sending failed!");
                /* Abort sending file */
                httpd_resp_sendstr_chunk(req, NULL);
                /* Respond with 500 Internal Server Error */
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to send file");
                return ESP_OK;
            }
        }
    } while (read_bytes > 0);
    /* Close file after sending complete */
    close(fd);
    ESP_LOGI(TAG, "File sending complete");
    /* Respond with an empty chunk to signal HTTP response completion */
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t handle_options_request(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    // Set CORS headers for OPTIONS request
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    // Send a blank response for OPTIONS request
    httpd_resp_send(req, NULL, 0);

    return ESP_OK;
}

bool check_settings_and_update(const cJSON * const root)
{
    if (!cJSON_IsObject(root)) return false;
    const cJSON *frequency = cJSON_GetObjectItem(root, "frequency");
    const cJSON *voltage = cJSON_GetObjectItem(root, "coreVoltage");
    if (frequency && (!cJSON_IsNumber(frequency) || !asic_frequency_valid(frequency->valuedouble))) return false;
    if (voltage && (!cJSON_IsNumber(voltage) ||
                    !asic_voltage_valid(&GLOBAL_STATE->DEVICE_CONFIG, voltage->valuedouble))) return false;
    if (GLOBAL_STATE->POWER_MANAGEMENT_MODULE.cooling &&
        (frequency || voltage || cJSON_GetObjectItem(root, "overheat_mode"))) return false;
    bool result = true;

    for (NvsConfigKey key = 0; key < NVS_CONFIG_COUNT; key++) {
        Settings *setting = nvs_config_get_settings(key);
        if (!setting->rest_name) continue;

        cJSON * item = cJSON_GetObjectItem(root, setting->rest_name);
        if (!item) continue;

        switch (setting->type) {
            case TYPE_STR: {
                if (!cJSON_IsString(item)) {
                    ESP_LOGW(TAG, "Invalid type for '%s', expected string", setting->rest_name);                            
                    result = false;
                } else {
                    const size_t str_value_len = strlen(item->valuestring);
                    if ((str_value_len < setting->min) || (str_value_len > setting->max)) {
                        ESP_LOGW(TAG, "Value '%s' for '%s' is out of length (%d-%d)", item->valuestring, setting->rest_name, setting->min, setting->max);
                        result = false;
                    }
                }
                break;
            }
            case TYPE_U16:
            case TYPE_I32: {
                if (!cJSON_IsNumber(item)) {
                    ESP_LOGW(TAG, "Invalid type for '%s', expected number", setting->rest_name);                            
                    result = false;
                } else if ((key == NVS_CONFIG_STRATUM_COIN || key == NVS_CONFIG_FALLBACK_STRATUM_COIN) &&
                           item->valuedouble != item->valueint) {
                    ESP_LOGW(TAG, "Coin selection must be an integer");
                    result = false;
                } else if ((cJSON_IsNumber(item) && item->valuedouble != item->valueint) ||
                           item->valueint < setting->min || item->valueint > setting->max) {
                    ESP_LOGW(TAG, "Value '%d' for '%s' is out of range", item->valueint, setting->rest_name);
                    result = false;
                }
                break;
            }
            case TYPE_U64: {
                if (!cJSON_IsNumber(item)) {
                    ESP_LOGW(TAG, "Invalid type for '%s', expected number", setting->rest_name);                            
                    result = false;
                } else if ((item->valuedouble < setting->min) || (item->valuedouble > setting->max)) {
                    ESP_LOGW(TAG, "Value '%lld' for '%s' is out of range", (long long)item->valuedouble, setting->rest_name);
                    result = false;
                }
                break;
            }
            case TYPE_FLOAT: {
                if (!cJSON_IsNumber(item)) {
                    ESP_LOGW(TAG, "Invalid type for '%s', expected number", setting->rest_name);                            
                    result = false;
                } else if ((item->valuedouble < setting->min) || (item->valuedouble > setting->max)) {
                    ESP_LOGW(TAG, "Value '%f' for '%s' is out of range", item->valuedouble, setting->rest_name);
                    result = false;
                }
                break;
            }
            case TYPE_BOOL: {
                if (!cJSON_IsNumber(item) && !cJSON_IsBool(item) && !cJSON_IsTrue(item) && !cJSON_IsFalse(item)) {
                    ESP_LOGW(TAG, "Invalid type for '%s', expected bool", setting->rest_name);                            
                    result = false;
                } else if ((cJSON_IsNumber(item) && item->valuedouble != item->valueint) ||
                           item->valueint < setting->min || item->valueint > setting->max) {
                    ESP_LOGW(TAG, "Value '%d' for '%s' is out of range", item->valueint, setting->rest_name);
                    result = false;
                }
                break;
            }
        }

        if (key == NVS_CONFIG_DISPLAY && (!cJSON_IsString(item) || get_display_config(item->valuestring) == NULL)) {
            ESP_LOGW(TAG, "Invalid display config: '%s'", item->valuestring);
            result = false;
        }
        if ((key == NVS_CONFIG_STRATUM_DIFFICULTY || key == NVS_CONFIG_FALLBACK_STRATUM_DIFFICULTY) &&
            cJSON_IsNumber(item) && item->valueint > 0 &&
            item->valueint < GLOBAL_STATE->DEVICE_CONFIG.family.asic.difficulty) {
            // The ASIC never reports nonces below its own difficulty: those shares would be lost.
            ESP_LOGW(TAG, "Suggested difficulty %d is below the ASIC difficulty %u (0 lets the pool decide)",
                     item->valueint, (unsigned)GLOBAL_STATE->DEVICE_CONFIG.family.asic.difficulty);
            result = false;
        }
        if (key == NVS_CONFIG_ROTATION && item->valueint != 0 && item->valueint != 90 && item->valueint != 180 && item->valueint != 270) {
            ESP_LOGW(TAG, "Invalid display rotation: '%d'", item->valueint);
            result = false;
        }
    }

    if (result) {
        // update NVS (if result is okay) and clean up    
        for (NvsConfigKey key = 0; key < NVS_CONFIG_COUNT; key++) {
            Settings *setting = nvs_config_get_settings(key);
            if (!setting || !setting->rest_name) continue;

            cJSON * item = cJSON_GetObjectItem(root, setting->rest_name);
            if (!item) continue;

            switch(setting->type) {
                case TYPE_STR:
                    nvs_config_set_string(key, item->valuestring);
                    break;
                case TYPE_U16:
                    nvs_config_set_u16(key, (uint16_t)item->valueint);
                    break;
                case TYPE_I32:
                    nvs_config_set_i32(key, item->valueint);
                    break;
                case TYPE_U64:
                    nvs_config_set_u64(key, (uint64_t)item->valuedouble);
                    break;
                case TYPE_BOOL:
                    nvs_config_set_bool(key, item->valueint != 0 || cJSON_IsTrue(item));
                    break;
                case TYPE_FLOAT:
                    nvs_config_set_float(key, (float)item->valuedouble);
                    break;
            }
        }
    }

    return result;
}

static esp_err_t PATCH_update_settings(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    const size_t total_len = req->content_len;
    size_t cur_len = 0;
    char * buf = ((rest_server_context_t *) (req->user_ctx))->scratch;
    int received = 0;
    if (!total_len || total_len >= SCRATCH_BUFSIZE) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid settings length");
        return ESP_FAIL;
    }
    while (cur_len < total_len) {
        received = httpd_req_recv(req, buf + cur_len, total_len - cur_len);
        if (received <= 0) {
            /* Respond with 500 Internal Server Error */
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to post control value");
            return ESP_OK;
        }
        cur_len += received;
    }
    buf[total_len] = '\0';

    cJSON * root = cJSON_Parse(buf);
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_OK;
    }

    if (!check_settings_and_update(root)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Wrong API input");
        return ESP_OK;
    }

    cJSON_Delete(root);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t POST_identify(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Identify mode enabled for 30s");

    httpd_resp_set_type(req, "application/json");

    cJSON * root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_OK;
    }

    if (GLOBAL_STATE->SYSTEM_MODULE.identify_mode_time_ms > 0) {
        GLOBAL_STATE->SYSTEM_MODULE.identify_mode_time_ms = 0;
        cJSON_AddStringToObject(root, "message", "The device no longer says \"Hi!\".");
    } else {
        GLOBAL_STATE->SYSTEM_MODULE.identify_mode_time_ms = 30000;
         cJSON_AddStringToObject(root, "message", "The device says \"Hi!\" for 30 seconds.");
    }

    esp_err_t res = HTTP_send_json(req, root, &api_common_prebuffer_len);

    cJSON_Delete(root);

    return res;
}

static esp_err_t POST_restart(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Restarting System because of API Request");

    httpd_resp_set_type(req, "application/json");

    cJSON * root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_OK;
    }

    cJSON_AddStringToObject(root, "message", "System will restart shortly.");

    // Send HTTP response before restarting
    esp_err_t res = HTTP_send_json(req, root, &api_common_prebuffer_len);

    cJSON_Delete(root);

    // Delay to ensure the response is sent
    vTaskDelay(1000 / portTICK_PERIOD_MS);

    // Restart the system
    incidents_mark_restart(false);
    esp_restart();

    // This return statement will never be reached, but it's good practice to include it
    return res;
}

static esp_err_t POST_dismiss_block_found(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Dismissing block found notification");

    httpd_resp_set_type(req, "application/json");

    cJSON * root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_OK;
    }

    GLOBAL_STATE->SYSTEM_MODULE.show_new_block = false;

    cJSON_AddNumberToObject(root, "blockFound", GLOBAL_STATE->SYSTEM_MODULE.block_found);
    cJSON_AddBoolToObject(root, "showNewBlock", GLOBAL_STATE->SYSTEM_MODULE.show_new_block);
    cJSON_AddStringToObject(root, "message", "Block found notification dismissed");

    esp_err_t res = HTTP_send_json(req, root, &api_common_prebuffer_len);

    cJSON_Delete(root);

    return res;
}

static esp_err_t send_diagnostics(httpd_req_t *req, bool incidents)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }
    if (set_cors_headers(req) != ESP_OK) return httpd_resp_send_500(req);

    const SystemModule *module = &GLOBAL_STATE->SYSTEM_MODULE;
    cJSON *body = incidents ? incidents_json() : pool_stats_json(
        module->pool_url, module->pool_port, module->fallback_pool_url, module->fallback_pool_port);
    if (!body) return httpd_resp_send_500(req);

    static int prebuffer[2] = {1024, 1024};
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t result = HTTP_send_json(req, body, &prebuffer[incidents]);
    cJSON_Delete(body);
    return result;
}

static esp_err_t GET_incidents(httpd_req_t *req) { return send_diagnostics(req, true); }
static esp_err_t GET_pool_stats(httpd_req_t *req) { return send_diagnostics(req, false); }

/* Simple handler for getting system handler */
static esp_err_t GET_system_info(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    char * ssid = nvs_config_get_string(NVS_CONFIG_WIFI_SSID);
    char * hostname = nvs_config_get_string(NVS_CONFIG_HOSTNAME);
    char * ipv4 = GLOBAL_STATE->SYSTEM_MODULE.ip_addr_str;
    char * ipv6 = GLOBAL_STATE->SYSTEM_MODULE.ipv6_addr_str;
    char * stratumURL = nvs_config_get_string(NVS_CONFIG_STRATUM_URL);
    char * fallbackStratumURL = nvs_config_get_string(NVS_CONFIG_FALLBACK_STRATUM_URL);
    char * stratumUser = nvs_config_get_string(NVS_CONFIG_STRATUM_USER);
    char * fallbackStratumUser = nvs_config_get_string(NVS_CONFIG_FALLBACK_STRATUM_USER);
    char * stratumCert = nvs_config_get_string(NVS_CONFIG_STRATUM_CERT);
    char * fallbackStratumCert = nvs_config_get_string(NVS_CONFIG_FALLBACK_STRATUM_CERT);
    char * display = nvs_config_get_string(NVS_CONFIG_DISPLAY);
    float frequency = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    
    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    char formattedMac[18];
    snprintf(formattedMac, sizeof(formattedMac), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    int8_t wifi_rssi = -90;
    get_wifi_current_rssi(&wifi_rssi);

    cJSON * root = cJSON_CreateObject();
    cJSON_AddFloatToObject(root, "power", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.power);
    cJSON_AddFloatToObject(root, "voltage", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.voltage);
    cJSON_AddFloatToObject(root, "current", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.current);
    cJSON_AddFloatToObject(root, "temp", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.chip_temp_avg);
    cJSON_AddFloatToObject(root, "temp2", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.chip_temp2_avg);
    cJSON_AddNumberToObject(root, "asicFanFull", ASIC_FAN_FULL_C);
    cJSON_AddNumberToObject(root, "asicShutdown", ASIC_SHUTDOWN_C);
    cJSON_AddNumberToObject(root, "vrFanFull", VR_FAN_FULL_C);
    cJSON_AddNumberToObject(root, "vrShutdown", VR_SHUTDOWN_C);
    cJSON_AddBoolToObject(root, "thermalBoost", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.thermal_boost);
    cJSON_AddFloatToObject(root, "vrTemp", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.vr_temp);
    cJSON_AddNumberToObject(root, "maxPower", GLOBAL_STATE->DEVICE_CONFIG.family.max_power);
    cJSON_AddNumberToObject(root, "nominalVoltage", GLOBAL_STATE->DEVICE_CONFIG.family.nominal_voltage);
    cJSON_AddFloatToObject(root, "hashRate", GLOBAL_STATE->SYSTEM_MODULE.current_hashrate);
    cJSON_AddFloatToObject(root, "hashRate_1m", GLOBAL_STATE->SYSTEM_MODULE.hashrate_1m);
    cJSON_AddFloatToObject(root, "hashRate_10m", GLOBAL_STATE->SYSTEM_MODULE.hashrate_10m);
    cJSON_AddFloatToObject(root, "hashRate_1h", GLOBAL_STATE->SYSTEM_MODULE.hashrate_1h);
    cJSON_AddFloatToObject(root, "expectedHashrate", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate);
    cJSON_AddFloatToObject(root, "errorPercentage", GLOBAL_STATE->SYSTEM_MODULE.error_percentage);
    cJSON_AddNumberToObject(root, "bestDiff", GLOBAL_STATE->SYSTEM_MODULE.best_nonce_diff);
    cJSON_AddNumberToObject(root, "bestSessionDiff", GLOBAL_STATE->SYSTEM_MODULE.best_session_nonce_diff);
    cJSON_AddNumberToObject(root, "poolDifficulty", GLOBAL_STATE->pool_difficulty);

    cJSON_AddNumberToObject(root, "isUsingFallbackStratum", GLOBAL_STATE->SYSTEM_MODULE.is_using_fallback);
    cJSON_AddStringToObject(root, "poolConnectionInfo", GLOBAL_STATE->SYSTEM_MODULE.pool_connection_info);

    cJSON_AddNumberToObject(root, "isPSRAMAvailable", GLOBAL_STATE->psram_is_available);

    cJSON_AddNumberToObject(root, "freeHeap", esp_get_free_heap_size());

    multi_heap_info_t internal;
    heap_caps_get_info(&internal, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    cJSON_AddNumberToObject(root, "freeHeapInternal", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(root, "minFreeHeapInternal", internal.minimum_free_bytes);
    cJSON_AddNumberToObject(root, "largestBlockInternal", internal.largest_free_block);
    cJSON_AddNumberToObject(root, "freeHeapSpiram", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    
    cJSON_AddNumberToObject(root, "coreVoltage", nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE));
    cJSON_AddNumberToObject(root, "coreVoltageActual", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.core_voltage);
    cJSON_AddFloatToObject(root, "frequency", frequency);
    cJSON_AddStringToObject(root, "ssid", ssid);
    cJSON_AddStringToObject(root, "macAddr", formattedMac);
    cJSON_AddStringToObject(root, "hostname", hostname);
    cJSON_AddStringToObject(root, "ipv4", ipv4);
    cJSON_AddStringToObject(root, "ipv6", ipv6);
    cJSON_AddStringToObject(root, "wifiStatus", GLOBAL_STATE->SYSTEM_MODULE.wifi_status);
    cJSON_AddNumberToObject(root, "wifiRSSI", wifi_rssi);
    cJSON_AddNumberToObject(root, "apEnabled", GLOBAL_STATE->SYSTEM_MODULE.ap_enabled);
    cJSON_AddNumberToObject(root, "sharesAccepted", GLOBAL_STATE->SYSTEM_MODULE.shares_accepted);
    cJSON_AddNumberToObject(root, "sharesRejected", GLOBAL_STATE->SYSTEM_MODULE.shares_rejected);

    cJSON *error_array = cJSON_CreateArray();
    cJSON_AddItemToObject(root, "sharesRejectedReasons", error_array);
    
    for (int i = 0; i < GLOBAL_STATE->SYSTEM_MODULE.rejected_reason_stats_count; i++) {
        cJSON *error_obj = cJSON_CreateObject();
        cJSON_AddStringToObject(error_obj, "message", GLOBAL_STATE->SYSTEM_MODULE.rejected_reason_stats[i].message);
        cJSON_AddNumberToObject(error_obj, "count", GLOBAL_STATE->SYSTEM_MODULE.rejected_reason_stats[i].count);
        cJSON_AddItemToArray(error_array, error_obj);
    }

    cJSON_AddNumberToObject(root, "uptimeSeconds", (esp_timer_get_time() - GLOBAL_STATE->SYSTEM_MODULE.start_time) / 1000000);
    cJSON_AddNumberToObject(root, "smallCoreCount", GLOBAL_STATE->DEVICE_CONFIG.family.asic.small_core_count);
    cJSON_AddStringToObject(root, "ASICModel", GLOBAL_STATE->DEVICE_CONFIG.family.asic.name);
    cJSON_AddStringToObject(root, "stratumURL", stratumURL);
    cJSON_AddNumberToObject(root, "stratumPort", nvs_config_get_u16(NVS_CONFIG_STRATUM_PORT));
    cJSON_AddStringToObject(root, "stratumUser", stratumUser);
    cJSON_AddNumberToObject(root, "stratumCoin", nvs_config_get_u16(NVS_CONFIG_STRATUM_COIN));
    cJSON_AddNumberToObject(root, "stratumSuggestedDifficulty", nvs_config_get_u16(NVS_CONFIG_STRATUM_DIFFICULTY));
    cJSON_AddNumberToObject(root, "stratumExtranonceSubscribe", nvs_config_get_bool(NVS_CONFIG_STRATUM_EXTRANONCE_SUBSCRIBE));
    cJSON_AddNumberToObject(root, "stratumTLS", nvs_config_get_u16(NVS_CONFIG_STRATUM_TLS));
    cJSON_AddStringToObject(root, "stratumCert", stratumCert);
    cJSON_AddNumberToObject(root, "stratumDecodeCoinbase", nvs_config_get_bool(NVS_CONFIG_STRATUM_DECODE_COINBASE));
    cJSON_AddStringToObject(root, "fallbackStratumURL", fallbackStratumURL);
    cJSON_AddNumberToObject(root, "fallbackStratumPort", nvs_config_get_u16(NVS_CONFIG_FALLBACK_STRATUM_PORT));
    cJSON_AddStringToObject(root, "fallbackStratumUser", fallbackStratumUser);
    cJSON_AddNumberToObject(root, "fallbackStratumCoin", nvs_config_get_u16(NVS_CONFIG_FALLBACK_STRATUM_COIN));
    cJSON_AddNumberToObject(root, "fallbackStratumSuggestedDifficulty", nvs_config_get_u16(NVS_CONFIG_FALLBACK_STRATUM_DIFFICULTY));
    cJSON_AddNumberToObject(root, "fallbackStratumExtranonceSubscribe", nvs_config_get_bool(NVS_CONFIG_FALLBACK_STRATUM_EXTRANONCE_SUBSCRIBE));
    cJSON_AddNumberToObject(root, "fallbackStratumTLS", nvs_config_get_u16(NVS_CONFIG_FALLBACK_STRATUM_TLS));
    cJSON_AddStringToObject(root, "fallbackStratumCert", fallbackStratumCert);
    cJSON_AddNumberToObject(root, "fallbackStratumDecodeCoinbase", nvs_config_get_bool(NVS_CONFIG_FALLBACK_STRATUM_DECODE_COINBASE));
    cJSON_AddFloatToObject(root, "responseTime", GLOBAL_STATE->SYSTEM_MODULE.response_time);

    cJSON_AddStringToObject(root, "version", GLOBAL_STATE->SYSTEM_MODULE.version);
    cJSON_AddStringToObject(root, "axeOSVersion", GLOBAL_STATE->SYSTEM_MODULE.axeOSVersion);

    cJSON_AddStringToObject(root, "idfVersion", esp_get_idf_version());
    cJSON_AddStringToObject(root, "boardVersion", GLOBAL_STATE->DEVICE_CONFIG.board_version);
    cJSON_AddStringToObject(root, "resetReason", miner_reset_reason(esp_reset_reason()));
    cJSON_AddStringToObject(root, "runningPartition", esp_ota_get_running_partition()->label);

    cJSON_AddNumberToObject(root, "overheat_mode", nvs_config_get_bool(NVS_CONFIG_OVERHEAT_MODE));
    cJSON_AddNumberToObject(root, "overclockEnabled", nvs_config_get_bool(NVS_CONFIG_OVERCLOCK_ENABLED));
    cJSON_AddStringToObject(root, "display", display);
    cJSON_AddNumberToObject(root, "rotation", nvs_config_get_u16(NVS_CONFIG_ROTATION));
    cJSON_AddNumberToObject(root, "invertscreen", nvs_config_get_bool(NVS_CONFIG_INVERT_SCREEN));
    cJSON_AddNumberToObject(root, "displayTimeout", nvs_config_get_i32(NVS_CONFIG_DISPLAY_TIMEOUT));

    cJSON_AddNumberToObject(root, "autofanspeed", nvs_config_get_bool(NVS_CONFIG_AUTO_FAN_SPEED));

    cJSON_AddFloatToObject(root, "fanspeed", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.fan_perc);
    cJSON_AddNumberToObject(root, "manualFanSpeed", nvs_config_get_u16(NVS_CONFIG_MANUAL_FAN_SPEED));
    cJSON_AddNumberToObject(root, "minFanSpeed", nvs_config_get_u16(NVS_CONFIG_MIN_FAN_SPEED));
    cJSON_AddNumberToObject(root, "temptarget", nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET));
    cJSON_AddNumberToObject(root, "fanrpm", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.fan_rpm);
    cJSON_AddNumberToObject(root, "fan2rpm", GLOBAL_STATE->POWER_MANAGEMENT_MODULE.fan2_rpm);

    cJSON_AddNumberToObject(root, "statsFrequency", nvs_config_get_u16(NVS_CONFIG_STATISTICS_FREQUENCY));

    cJSON_AddNumberToObject(root, "blockFound", GLOBAL_STATE->SYSTEM_MODULE.block_found);
    cJSON_AddBoolToObject(root, "showNewBlock", GLOBAL_STATE->SYSTEM_MODULE.show_new_block);

    if (GLOBAL_STATE->SYSTEM_MODULE.power_fault > 0) {
        cJSON_AddStringToObject(root, "power_fault", VCORE_get_fault_string(GLOBAL_STATE));
    }

    if (GLOBAL_STATE->network_nonce_diff > 0) {
        cJSON_AddNumberToObject(root, "networkDifficulty", GLOBAL_STATE->network_nonce_diff);
    }
    zpool_job_header_t job_header;
    if (stratum_get_zpool_job_header(&job_header)) {
        cJSON *job = cJSON_AddObjectToObject(root, "zpoolJobHeader");
        if (job) {
            char hex[9];
            cJSON_AddStringToObject(job, "jobId", job_header.job_id);
            cJSON_AddStringToObject(job, "previousBlockHash", job_header.previous_block_hash);
            snprintf(hex, sizeof(hex), "%08" PRIx32, job_header.version);
            cJSON_AddStringToObject(job, "version", hex);
            snprintf(hex, sizeof(hex), "%08" PRIx32, job_header.bits);
            cJSON_AddStringToObject(job, "bits", hex);
            cJSON_AddNumberToObject(job, "timestamp", job_header.timestamp);
            cJSON_AddNumberToObject(job, "difficulty", job_header.difficulty);
            if (job_header.height > 0) cJSON_AddNumberToObject(job, "height", job_header.height);
        }
    }
    if (GLOBAL_STATE->block_height > 0) {
        cJSON_AddNumberToObject(root, "blockHeight", GLOBAL_STATE->block_height);
        cJSON_AddStringToObject(root, "scriptsig", GLOBAL_STATE->scriptsig);
        const mining_network_params_t *coin = mining_network_params(GLOBAL_STATE->coinbase_network);
        cJSON_AddStringToObject(root, "coinbaseCurrency", coin->symbol);
        cJSON_AddNumberToObject(root, "coinbaseDecimals", coin->decimals);

        cJSON *outputs_array = cJSON_CreateArray();
        for (int i = 0; i < GLOBAL_STATE->coinbase_output_count; i++) {
            cJSON *output_obj = cJSON_CreateObject();
            cJSON_AddNumberToObject(output_obj, "value", GLOBAL_STATE->coinbase_outputs[i].value_satoshis);
            cJSON_AddStringToObject(output_obj, "address", GLOBAL_STATE->coinbase_outputs[i].address);
            cJSON_AddItemToArray(outputs_array, output_obj);
        }
        cJSON_AddItemToObject(root, "coinbaseOutputs", outputs_array);
        cJSON_AddNumberToObject(root, "coinbaseValueTotalSatoshis", GLOBAL_STATE->coinbase_value_total_satoshis);
        cJSON_AddNumberToObject(root, "coinbaseValueUserSatoshis", GLOBAL_STATE->coinbase_value_user_satoshis);
    }

    cJSON *hashrate_monitor = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "hashrateMonitor", hashrate_monitor);
    
    cJSON *asics_array = cJSON_CreateArray();
    cJSON_AddItemToObject(hashrate_monitor, "asics", asics_array);

    if (GLOBAL_STATE->HASHRATE_MONITOR_MODULE.is_initialized) {
        for (int asic_nr = 0; asic_nr < GLOBAL_STATE->DEVICE_CONFIG.family.asic_count; asic_nr++) {
            cJSON *asic = cJSON_CreateObject();
            cJSON_AddItemToArray(asics_array, asic);
            cJSON_AddFloatToObject(asic, "total", GLOBAL_STATE->HASHRATE_MONITOR_MODULE.total_measurement[asic_nr].hashrate);

            int hash_domains = GLOBAL_STATE->DEVICE_CONFIG.family.asic.hash_domains;
            cJSON* hash_domain_array = cJSON_CreateArray();
            for (int domain_nr = 0; domain_nr < hash_domains; domain_nr++) {
                cJSON *hashrate = cJSON_CreateFloat(GLOBAL_STATE->HASHRATE_MONITOR_MODULE.domain_measurements[asic_nr][domain_nr].hashrate);
                cJSON_AddItemToArray(hash_domain_array, hashrate);
            }
            cJSON_AddItemToObject(asic, "domains", hash_domain_array);

            cJSON_AddNumberToObject(asic, "errorCount", GLOBAL_STATE->HASHRATE_MONITOR_MODULE.error_measurement[asic_nr].value);
        }
    }

    free(ssid);
    free(hostname);
    free(stratumURL);
    free(fallbackStratumURL);
    free(stratumCert);
    free(fallbackStratumCert);
    free(stratumUser);
    free(fallbackStratumUser);
    free(display);

    esp_err_t res = HTTP_send_json(req, root, &system_info_prebuffer_len);

    cJSON_Delete(root);

    return res;
}

static bool send_statistics_chunk(void *req, const char *data, size_t length)
{
    return httpd_resp_send_chunk(req, data, length) == ESP_OK;
}

static esp_err_t GET_system_statistics(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_OK;
    }

    // The HTTP server handles these requests serially. Reuse its scratch
    // space for query parsing, then for bounded chunks of the response.
    char *buf = ((rest_server_context_t *)req->user_ctx)->scratch;
    size_t len = httpd_req_get_url_query_len(req);
    uint32_t selection = 0;
    if (len >= SCRATCH_BUFSIZE / 2) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Query too long");
    }
    if (len && httpd_req_get_url_query_str(req, buf, len + 1) == ESP_OK) {
        char *columns = buf + SCRATCH_BUFSIZE / 2;
        if (httpd_query_key_value(buf, "columns", columns, SCRATCH_BUFSIZE / 2) == ESP_OK) {
            selection = statistics_columns(columns);
        }
    }
    if (!statistics_json(buf, SCRATCH_BUFSIZE, selection, esp_timer_get_time() / 1000,
                         send_statistics_chunk, req)) return ESP_FAIL;
    return httpd_resp_send_chunk(req, NULL, 0);
}

// The HTTP task serializes GETs and uploads. Never access SPIFFS while its
// backing partition is being replaced, including during recovery uploads.
static esp_err_t install_www(const esp_partition_t *partition, const uint8_t *image)
{
    enum { CHUNK = 4096 };
    uint8_t *block = heap_caps_malloc(CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!block) return ESP_ERR_NO_MEM;
    esp_err_t err = ESP_OK;
    if (esp_spiffs_mounted(NULL)) {
        err = esp_vfs_spiffs_unregister(NULL);
        if (err != ESP_OK) goto done;
    }
    web_ready = false;
    strcpy(GLOBAL_STATE->SYSTEM_MODULE.axeOSVersion, "Unknown");
    err = esp_partition_erase_range(partition, 0, partition->size);
    if (err != ESP_OK) goto done;
    for (size_t pos = 0; pos < partition->size; pos += CHUNK) {
        // Flash operations can temporarily disable the external RAM cache.
        memcpy(block, image + pos, CHUNK);
        err = esp_partition_write(partition, pos, block, CHUNK);
        if (err != ESP_OK) goto done;
        memset(block, 0, CHUNK);
        err = esp_partition_read(partition, pos, block, CHUNK);
        if (err != ESP_OK) goto done;
        if (memcmp(block, image + pos, CHUNK)) {
            err = ESP_ERR_INVALID_CRC;
            goto done;
        }
        snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Writing %u%%",
                 (unsigned)((pos + CHUNK) * 100 / partition->size));
    }
    if (!mount_web()) err = ESP_FAIL;
done:
    free(block);
    return err;
}

esp_err_t POST_WWW_update(httpd_req_t *req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }
    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) != ESP_OK || mode != WIFI_MODE_STA) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Not allowed in AP mode");
        return ESP_FAIL;
    }
    const esp_partition_t *partition =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "www");
    if (!partition || !partition->size || partition->size % 4096) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    if (req->content_len != partition->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Wrong WWW image size");
        return ESP_FAIL;
    }
    // A disconnected browser must leave the existing interface untouched.
    uint8_t *image = heap_caps_malloc(partition->size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!image) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Not enough PSRAM for www.bin");
        return ESP_FAIL;
    }
    SystemModule *module = &GLOBAL_STATE->SYSTEM_MODULE;
    module->is_firmware_update = true;
    snprintf(module->firmware_update_filename, 20, "www.bin");
    const char *error = NULL;
    httpd_err_code_t status = HTTPD_500_INTERNAL_SERVER_ERROR;
    for (size_t pos = 0; pos < partition->size;) {
        int n = httpd_req_recv(req, (char *)image + pos, MIN(8192, partition->size - pos));
        if (n <= 0) {
            error = "Incomplete WWW upload";
            goto done;
        }
        pos += n;
        snprintf(module->firmware_update_status, 20, "Receiving %u%%", (unsigned)(pos * 100 / partition->size));
    }
    if (!www_image_valid(image, partition->size)) {
        status = HTTPD_400_BAD_REQUEST;
        error = "Invalid AxeOS SPIFFS image";
        goto done;
    }
    snprintf(module->firmware_update_status, 20, "Installing...");
    esp_err_t result = install_www(partition, image);
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "AxeOS installation failed: %s", esp_err_to_name(result));
        error = "AxeOS installation failed. Retry at /recovery";
    }
done:
    free(image);
    module->is_firmware_update = false;
    if (error) {
        httpd_resp_send_err(req, status, error);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "WWW update complete\n");
}

/*
 * Handle OTA file upload
 */
esp_err_t POST_OTA_update(httpd_req_t * req)
{
    if (is_network_allowed(req) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
    }

    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) != ESP_OK || mode != WIFI_MODE_STA)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Not allowed in AP mode");
        return ESP_OK;
    }
    
    char buf[1000];
    esp_ota_handle_t ota_handle;
    size_t remaining = req->content_len;

    const esp_partition_t * ota_partition = esp_ota_get_next_update_partition(NULL);
    if (!ota_partition || !remaining || remaining > ota_partition->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid OTA image size");
        return ESP_FAIL;
    }
    if (esp_ota_begin(ota_partition, remaining, &ota_handle) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    GLOBAL_STATE->SYSTEM_MODULE.is_firmware_update = true;
    snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_filename, 20, "esp-miner.bin");
    snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Starting...");

    while (remaining > 0) {
        int recv_len = httpd_req_recv(req, buf, MIN(remaining, sizeof(buf)));

        if (recv_len <= 0) {
            esp_ota_abort(ota_handle);
            snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Protocol Error");
            GLOBAL_STATE->SYSTEM_MODULE.is_firmware_update = false;
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Protocol Error");
            return ESP_FAIL;
        }

        // Successful Upload: Flash firmware chunk
        if (esp_ota_write(ota_handle, (const void *) buf, recv_len) != ESP_OK) {
            esp_ota_abort(ota_handle);
            snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Write Error");
            GLOBAL_STATE->SYSTEM_MODULE.is_firmware_update = false;
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Write Error");
            return ESP_FAIL;
        }

        remaining -= recv_len;
        uint8_t percentage = 100 - ((remaining * 100 / req->content_len));

        snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Working (%d%%)", percentage);
    }

    // Validate and switch to new OTA image and reboot
    if (esp_ota_end(ota_handle) != ESP_OK || esp_ota_set_boot_partition(ota_partition) != ESP_OK) {
        snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Validation Error");
        GLOBAL_STATE->SYSTEM_MODULE.is_firmware_update = false;
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Validation / Activation Error");
        return ESP_FAIL;
    }

    snprintf(GLOBAL_STATE->SYSTEM_MODULE.firmware_update_status, 20, "Rebooting...");

    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, "Firmware update complete, rebooting now!\n");
    ESP_LOGI(TAG, "Restarting System because of Firmware update complete");
    vTaskDelay(1000 / portTICK_PERIOD_MS);
    incidents_mark_restart(true);
    esp_restart();

    return ESP_OK;
}

// HTTP Error (404) Handler - Redirects all requests to the root page
esp_err_t http_404_error_handler(httpd_req_t * req, httpd_err_code_t err)
{
    // Set status
    httpd_resp_set_status(req, "302 Temporary Redirect");
    // Redirect to the "/" root directory
    httpd_resp_set_hdr(req, "Location", "/");
    // iOS requires content in the response to detect a captive portal, simply redirecting is not sufficient.
    httpd_resp_send(req, "Redirect to the captive portal", HTTPD_RESP_USE_STRLEN);

    ESP_LOGI(TAG, "Redirecting to root");
    return ESP_OK;
}

esp_err_t start_rest_server(void * pvParameters)
{
    GLOBAL_STATE = (GlobalState *) pvParameters;
    
    // Initialize the ASIC API with the global state
    asic_api_init(GLOBAL_STATE);
    const char * base_path = "";

    strcpy(GLOBAL_STATE->SYSTEM_MODULE.axeOSVersion, "Unknown");
    if (!mount_web()) ESP_LOGW(TAG, "Serving embedded AxeOS recovery page");

    REST_CHECK(base_path, "wrong base path", err);
    rest_server_context_t * rest_context = heap_caps_calloc(1, sizeof(*rest_context), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rest_context) rest_context = calloc(1, sizeof(*rest_context));
    REST_CHECK(rest_context, "No memory for rest context", err);
    strlcpy(rest_context->base_path, base_path, sizeof(rest_context->base_path));

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.stack_size = 8192;
    config.max_open_sockets = 20;
    config.max_uri_handlers = 26;
    config.close_fn = websocket_close_fn;
    config.lru_purge_enable = true;
    // Detect dead clients (closed tab, sleeping phone) and free their sockets.
    config.keep_alive_enable = true;

    ESP_LOGI(TAG, "Starting HTTP Server");
    REST_CHECK(httpd_start(&server, &config) == ESP_OK, "Start server failed", err_start);

    httpd_uri_t api_options_uri = {
        .uri = "/api/*", 
        .method = HTTP_OPTIONS, 
        .handler = handle_options_request, 
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &api_options_uri);

    httpd_uri_t recovery_explicit_get_uri = {
        .uri = "/recovery", 
        .method = HTTP_GET, 
        .handler = rest_recovery_handler, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &recovery_explicit_get_uri);
    
    // Register theme API endpoints
    ESP_ERROR_CHECK(register_theme_api_endpoints(server, rest_context));

    /* URI handler for fetching system info */
    httpd_uri_t system_info_get_uri = {
        .uri = "/api/system/info", 
        .method = HTTP_GET, 
        .handler = GET_system_info, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_info_get_uri);

    const httpd_uri_t incident_route = {
        .uri = "/api/system/incidents", .method = HTTP_GET, .handler = GET_incidents,
    };
    const httpd_uri_t pool_stats_route = {
        .uri = "/api/system/pools", .method = HTTP_GET, .handler = GET_pool_stats,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &incident_route));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &pool_stats_route));

    /* URI handler for fetching system asic values */
    httpd_uri_t system_asic_get_uri = {
        .uri = "/api/system/asic", 
        .method = HTTP_GET, 
        .handler = GET_system_asic, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_asic_get_uri);

    /* URI handler for fetching system statistic values */
    httpd_uri_t system_statistics_get_uri = {
        .uri = "/api/system/statistics", 
        .method = HTTP_GET, 
        .handler = GET_system_statistics, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_statistics_get_uri);

    /* URI handler for WiFi scan */
    httpd_uri_t wifi_scan_get_uri = {
        .uri = "/api/system/wifi/scan",
        .method = HTTP_GET,
        .handler = GET_wifi_scan,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &wifi_scan_get_uri);

    httpd_uri_t system_identify_uri = {
        .uri = "/api/system/identify", .method = HTTP_POST, 
        .handler = POST_identify, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_identify_uri);

    httpd_uri_t system_restart_uri = {
        .uri = "/api/system/restart", .method = HTTP_POST, 
        .handler = POST_restart, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_restart_uri);

    httpd_uri_t system_restart_options_uri = {
        .uri = "/api/system/restart", 
        .method = HTTP_OPTIONS, 
        .handler = handle_options_request, 
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &system_restart_options_uri);

    httpd_uri_t system_dismiss_block_found_uri = {
        .uri = "/api/system/blockFound/dismiss", 
        .method = HTTP_POST, 
        .handler = POST_dismiss_block_found, 
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &system_dismiss_block_found_uri);

    httpd_uri_t update_system_settings_uri = {
        .uri = "/api/system", 
        .method = HTTP_PATCH, 
        .handler = PATCH_update_settings, 
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &update_system_settings_uri);

    httpd_uri_t update_post_ota_firmware = {
        .uri = "/api/system/OTA", 
        .method = HTTP_POST, 
        .handler = POST_OTA_update, 
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &update_post_ota_firmware);

    httpd_uri_t update_post_ota_www = {
        .uri = "/api/system/OTAWWW", 
        .method = HTTP_POST, 
        .handler = POST_WWW_update, 
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &update_post_ota_www);

    httpd_uri_t ws = {
        .uri = "/api/ws", 
        .method = HTTP_GET, 
        .handler = websocket_handler, 
        .user_ctx = NULL, 
        .is_websocket = true,
        // ESP-IDF >= 6.0.1 no longer calls the handler for the handshake; this
        // restores the HTTP_GET call that registers each log client.
#if CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
        .ws_post_handshake_cb = websocket_handler,
#endif
    };
    httpd_register_uri_handler(server, &ws);

    httpd_uri_t api_common_uri = {
        .uri = "/api/*",
        .method = HTTP_ANY,
        .handler = rest_api_common_handler,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &api_common_uri);
    /* URI handler for getting web server files */
    httpd_uri_t common_get_uri = {
        .uri = "/*",
        .method = HTTP_GET,
        .handler = rest_common_get_handler,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &common_get_uri);

    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, http_404_error_handler);

    // Start websocket log handler thread
    xTaskCreateWithCaps(websocket_task, "websocket_task", 8192, server, 2, NULL, MALLOC_CAP_SPIRAM);

    // Start the DNS server that will redirect all queries to the softAP IP
    dns_server_config_t dns_config = DNS_SERVER_CONFIG_SINGLE("*" /* all A queries */, "WIFI_AP_DEF" /* softAP netif ID */);
    start_dns_server(&dns_config);

    return ESP_OK;
err_start:
    free(rest_context);
err:
    return ESP_FAIL;
}
