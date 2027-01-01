// Production functions extracted by tools/test_robustness.py, with mocked hardware.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

typedef int esp_err_t;
typedef void *i2c_master_dev_handle_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define ESP_LOG_BUFFER_HEX(...) ((void)0)
#define esp_err_to_name(e) ""
#define PREAMBLE 0xAA55
#include "crc.h"

static uint8_t wire[4096];
static int wire_len, wire_pos;
static int16_t SERIAL_rx(uint8_t *buf, uint16_t size, uint16_t timeout_ms)
{
    (void)timeout_ms;
    int n = wire_len - wire_pos < size ? wire_len - wire_pos : size;
    memcpy(buf, wire + wire_pos, n);
    wire_pos += n;
    return n;
}
void SERIAL_clear_buffer(void) { wire_pos = wire_len; }

static uint8_t tach[2];
static i2c_master_dev_handle_t emc2101_dev_handle, EMC2103_dev_handle, EMC2302_dev_handle;
static esp_err_t i2c_bitaxe_register_read(i2c_master_dev_handle_t h, uint8_t reg, uint8_t *out, size_t len)
{
    (void)h; (void)reg;
    memcpy(out, tach, len);
    return ESP_OK;
}
#define EMC2101_TACH_LSB 0x46
#define EMC2101_TACH_MSB 0x47
#define EMC2103_TACH_LSB 0x4f
#define EMC2103_TACH_MSB 0x4e

#include "extracted.h"

static void frame(uint8_t tag)
{
    uint8_t f[11] = {0xAA, 0x55, tag, 0xAA, 0x55, tag, 1, 2, 3, 4, 0};
    for (int c = 0; c < 32; c++) { // Trailing CRC that makes the whole response check to 0
        f[10] = 0x80 | c;
        if (crc5(f + 2, 9) == 0) break;
    }
    assert(crc5(f + 2, 9) == 0);
    memcpy(wire + wire_len, f, 11);
    wire_len += 11;
}

static int count_valid(void)
{
    uint8_t out[11];
    int valid = 0;
    while (wire_pos < wire_len) if (receive_work(out, 11) == ESP_OK) valid++;
    return valid;
}

static void serial(void)
{
    for (int noise = 0; noise <= 24; noise++) {
        wire_len = wire_pos = 0;
        frame(1);
        for (int i = 0; i < noise; i++) wire[wire_len++] = i % 3 ? 0xAA : 0x55 + i;
        for (int i = 2; i < 7; i++) frame(i);
        assert(count_valid() == 6); // Stray bytes never cost a valid nonce
    }
    for (int lost = 11; lost < 22; lost++) {
        wire_len = wire_pos = 0;
        for (int i = 0; i < 6; i++) frame(i);
        memmove(wire + lost, wire + lost + 1, --wire_len - lost);
        assert(count_valid() == 5); // A lost byte costs its own response only
    }
    wire_len = wire_pos = 0;
    frame(1); frame(2); frame(3);
    wire[16] ^= 4;
    assert(count_valid() == 2);
}

static void fans(void)
{
    memset(tach, 0, 2);
    assert(EMC2101_get_fan_speed() == 0 && EMC2103_get_fan_speed() == 0 && get_fan_speed(0, 2) == 0);
    tach[0] = tach[1] = 0x04; // 0x0404 = 1028
    assert(EMC2101_get_fan_speed() == 5400000 / 1028);
    memset(tach, 0xff, 2);
    assert(EMC2101_get_fan_speed() == 0);
}

static void dns(void)
{
    char name[128];
    char good[] = "\3www\7example\3com\0\0\1\0\1";
    size_t size = sizeof(good) - 1;
    char *end = parse_dns_name(good, good + size, name, sizeof(name));
    assert(end == good + 17 && !strcmp(name, "www.example.com"));
    for (int length = 0; length < 256; length++) {
        char *packet = malloc(20); // Exact size: ASan sees any read past it
        memset(packet, 'a', 20);
        packet[0] = (char)length;
        char *result = parse_dns_name(packet, packet + 20, name, sizeof(name));
        assert(!result || result <= packet + 20);
        free(packet);
    }
}

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : "";
    if (!*only || !strcmp(only, "serial")) serial();
    if (!*only || !strcmp(only, "fans")) fans();
    if (!*only || !strcmp(only, "dns")) dns();
    puts("PASS: serial resynchronization, zero fan counters, malformed DNS names");
}
