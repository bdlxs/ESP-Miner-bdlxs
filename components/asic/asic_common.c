#include <string.h>
#include <stdbool.h>

#include "asic_common.h"
#include "serial.h"
#include "esp_log.h"
#include "crc.h"

#define PREAMBLE 0xAA55

static const char * TAG = "common";

unsigned char _reverse_bits(unsigned char num)
{
    unsigned char reversed = 0;
    int i;

    for (i = 0; i < 8; i++) {
        reversed <<= 1;      // Left shift the reversed variable by 1
        reversed |= num & 1; // Use bitwise OR to set the rightmost bit of reversed to the current bit of num
        num >>= 1;           // Right shift num by 1 to get the next bit
    }

    return reversed;
}

int _largest_power_of_two(int num)
{
    int power = 0;

    while (num > 1) {
        num = num >> 1;
        power++;
    }

    return 1 << power;
}

int count_asic_chips(uint16_t asic_count, uint16_t chip_id, int chip_id_response_length)
{
    uint8_t buffer[11] = {0};

    int chip_counter = 0;
    while (true) {
        int received = SERIAL_rx(buffer, chip_id_response_length, 1000);
        if (received == 0) break;

        if (received == -1) {
            ESP_LOGE(TAG, "Error reading CHIP_ID");
            break;
        }

        if (received != chip_id_response_length) {
            ESP_LOGE(TAG, "Invalid CHIP_ID response length: expected %d, got %d", chip_id_response_length, received);
            ESP_LOG_BUFFER_HEX(TAG, buffer, received);
            break;
        }

        uint16_t received_preamble = (buffer[0] << 8) | buffer[1];
        if (received_preamble != PREAMBLE) {
            ESP_LOGW(TAG, "Preamble mismatch: expected 0x%04x, got 0x%04x", PREAMBLE, received_preamble);
            ESP_LOG_BUFFER_HEX(TAG, buffer, received);
            continue;
        }

        uint16_t received_chip_id = (buffer[2] << 8) | buffer[3];
        if (received_chip_id != chip_id) {
            ESP_LOGW(TAG, "CHIP_ID response mismatch: expected 0x%04x, got 0x%04x", chip_id, received_chip_id);
            ESP_LOG_BUFFER_HEX(TAG, buffer, received);
            continue;
        }

        if (crc5(buffer + 2, received - 2) != 0) {
            ESP_LOGW(TAG, "Checksum failed on CHIP_ID response");
            ESP_LOG_BUFFER_HEX(TAG, buffer, received);
            continue;
        }

        ESP_LOGI(TAG, "Chip %d detected: CORE_NUM: 0x%02x ADDR: 0x%02x", chip_counter, buffer[4], buffer[5]);

        chip_counter++;
    }    
    
    if (chip_counter != asic_count) {
        ESP_LOGW(TAG, "%i chip(s) detected on the chain, expected %i", chip_counter, asic_count);
    }

    return chip_counter;
}

// The rest of a started response follows within 1 ms, even at 115200 baud.
#define RESPONSE_TAIL_TIMEOUT_MS 50

// Reads one valid response. After a lost or stray byte it looks for the next preamble in
// what it already has: emptying the buffer would also drop the valid nonces that follow.
esp_err_t receive_work(uint8_t * buffer, int buffer_size)
{
    int held = 0;
    bool reported = false;
    while (true) {
        int received = SERIAL_rx(buffer + held, buffer_size - held, held ? RESPONSE_TAIL_TIMEOUT_MS : 10000);
        if (received < 0) {
            ESP_LOGE(TAG, "UART error in serial RX");
            return ESP_FAIL;
        }
        held += received;
        if (held < buffer_size) {
            if (held == 0) ESP_LOGD(TAG, "UART timeout in serial RX");
            else ESP_LOGW(TAG, "Incomplete response dropped (%i bytes)", held);
            return ESP_FAIL;
        }

        const bool preamble = buffer[0] == (PREAMBLE >> 8) && buffer[1] == (PREAMBLE & 0xFF);
        if (preamble && crc5(buffer + 2, buffer_size - 2) == 0) return ESP_OK;
        if (!reported) {
            ESP_LOGW(TAG, "%s on response, resynchronizing", preamble ? "Checksum failed" : "Preamble mismatch");
            ESP_LOG_BUFFER_HEX(TAG, buffer, buffer_size);
            reported = true;
        }

        int next = 1;
        while (next < buffer_size && !(buffer[next] == (PREAMBLE >> 8) &&
               (next + 1 == buffer_size || buffer[next + 1] == (PREAMBLE & 0xFF)))) next++;
        held = buffer_size - next;
        memmove(buffer, buffer + next, held);
    }
}

void get_difficulty_mask(uint16_t difficulty, uint8_t *job_difficulty_mask)
{
    // The mask must be a power of 2 so there are no holes
    // Correct:   {0b00000000, 0b00000000, 0b11111111, 0b11111111}
    // Incorrect: {0b00000000, 0b00000000, 0b11100111, 0b11111111}
    difficulty = _largest_power_of_two(difficulty) - 1;

    job_difficulty_mask[0] = 0x00;
    job_difficulty_mask[1] = 0x14; // TICKET_MASK

    // convert difficulty into char array
    // Ex: 256 = {0b00000000, 0b00000000, 0b00000000, 0b11111111}, {0x00, 0x00, 0x00, 0xff}
    // Ex: 512 = {0b00000000, 0b00000000, 0b00000001, 0b11111111}, {0x00, 0x00, 0x01, 0xff}
    job_difficulty_mask[2] = _reverse_bits((difficulty >> 24) & 0xFF);
    job_difficulty_mask[3] = _reverse_bits((difficulty >> 16) & 0xFF);
    job_difficulty_mask[4] = _reverse_bits((difficulty >>  8) & 0xFF);
    job_difficulty_mask[5] = _reverse_bits( difficulty        & 0xFF);
}
