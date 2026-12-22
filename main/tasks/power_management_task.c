#include <string.h>
#include "INA260.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "math.h"
#include "mining.h"
#include "nvs_config.h"
#include "serial.h"
#include "TPS546.h"
#include "vcore.h"
#include "thermal.h"
#include "thermal_limits.h"
#include "PID.h"
#include "power.h"
#include "asic.h"
#include "bm1370.h"
#include "utils.h"
#include "asic_init.h"
#include "asic_limits.h"
#include "frequency_transition_bmXX.h"
#include "asic_reset.h"
#include "driver/uart.h"

#define POLL_RATE 1800
#define SAFE_TEMP 45.0
// About 5 s of failed fan commands (the fan task retries at full speed meanwhile)
// before the ASIC is stopped: one I2C error is not a cooling failure.
#define FAN_FAULT_CYCLES 3
// Recoveries in a row caused by unreadable sensors before mining stops for good.
#define SENSOR_RECOVERY_LIMIT 5

static const char * TAG = "power_management";

static float expected_hashrate(GlobalState * GLOBAL_STATE, float frequency)
{
    return frequency * GLOBAL_STATE->DEVICE_CONFIG.family.asic.small_core_count * GLOBAL_STATE->DEVICE_CONFIG.family.asic_count / 1000.0;
}

static uint16_t read_settings(GlobalState *state, float *frequency)
{
    static asic_settings_source logged = ASIC_SETTINGS_STORED;
    *frequency = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    uint16_t mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
    const asic_settings_source source = asic_resolve_settings(&state->DEVICE_CONFIG, frequency, &mv);
    // Called on every poll: log only when the outcome changes.
    if (source != logged) {
        logged = source;
        if (source == ASIC_SETTINGS_DEFAULTS) {
            ESP_LOGW(TAG, "Stored core voltage is out of range: using defaults %g MHz / %u mV", *frequency, mv);
        } else if (source == ASIC_SETTINGS_DEFAULT_FREQUENCY) {
            ESP_LOGW(TAG, "Stored frequency is out of range: using default %g MHz at %u mV", *frequency, mv);
        }
    }
    return mv;
}

void POWER_MANAGEMENT_init_frequency(void * pvParameters)
{
    GlobalState * GLOBAL_STATE = (GlobalState *) pvParameters;
    float frequency;
    read_settings(GLOBAL_STATE, &frequency);
    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value = frequency;
    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate = expected_hashrate(GLOBAL_STATE, frequency);
    
    char expected_hashrate_str[16] = {0};
    suffixString(GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate * 1e6, expected_hashrate_str, sizeof(expected_hashrate_str), 0);
    ESP_LOGI(TAG, "ASIC Frequency: %g MHz, Expected hashrate: %sH/s", frequency, expected_hashrate_str);
}

void POWER_MANAGEMENT_task(void * pvParameters)
{
    ESP_LOGI(TAG, "Starting");

    GlobalState * GLOBAL_STATE = (GlobalState *) pvParameters;

    PowerManagementModule * power_management = &GLOBAL_STATE->POWER_MANAGEMENT_MODULE;
    SystemModule * sys_module = &GLOBAL_STATE->SYSTEM_MODULE;

    uint16_t last_core_voltage = 0;
    uint16_t observed_mv = 0;
    float observed_target = 0;
    unsigned sensor_errors = 0;
    unsigned fan_fault_cycles = 0;
    unsigned sensor_recoveries = 0;
    vTaskDelay(pdMS_TO_TICKS(500));

    while (1) {
        power_management->voltage = Power_get_input_voltage(GLOBAL_STATE);
        power_management->power = Power_get_power(GLOBAL_STATE);
        power_management->current = Power_get_current(GLOBAL_STATE);
        power_management->core_voltage = VCORE_get_voltage_mv(GLOBAL_STATE);

        power_management->chip_temp_avg = Thermal_get_chip_temp(GLOBAL_STATE);
        power_management->chip_temp2_avg = Thermal_get_chip_temp2(GLOBAL_STATE);

        power_management->vr_temp = Power_get_vreg_temp(GLOBAL_STATE);
        float t1 = power_management->chip_temp_avg;
        float t2 = power_management->chip_temp2_avg;
        float vr = power_management->vr_temp;
        bool overheated = thermal_shutdown(t1, t2, vr);
        power_management->thermal_boost = thermal_full_fan(power_management->thermal_boost, t1, t2, vr);

        bool missing_temp = power_management->vr_temp < 0 ||
            (GLOBAL_STATE->ASIC_initalized && (!isfinite(power_management->chip_temp_avg) ||
                power_management->chip_temp_avg < 0 ||
                ((GLOBAL_STATE->DEVICE_CONFIG.EMC2103 || GLOBAL_STATE->DEVICE_CONFIG.TMP1075) &&
                 (!isfinite(power_management->chip_temp2_avg) || power_management->chip_temp2_avg < 0))));
        if (missing_temp) power_management->thermal_boost = true;
        sensor_errors = missing_temp ? sensor_errors + 1 : 0;
        fan_fault_cycles = power_management->fan_fault ? fan_fault_cycles + 1 : 0;
        const bool fan_failed = fan_fault_cycles >= FAN_FAULT_CYCLES;
        if (!fan_failed && !overheated &&
            missing_temp && sensor_errors < 3) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (!missing_temp && GLOBAL_STATE->ASIC_initalized) sensor_recoveries = 0;
        if (missing_temp || fan_failed || overheated) {
            if (missing_temp) ESP_LOGE(TAG, "Temperature reading unavailable");
            if (fan_failed) ESP_LOGE(TAG, "Fan control unavailable");
            if (overheated && power_management->chip_temp2_avg > 0) {
                ESP_LOGE(TAG, "OVERHEAT! VR: %fC ASIC1: %fC ASIC2: %fC", power_management->vr_temp, power_management->chip_temp_avg, power_management->chip_temp2_avg);
            } else if (overheated) {
                ESP_LOGE(TAG, "OVERHEAT! VR: %fC ASIC: %fC", power_management->vr_temp, power_management->chip_temp_avg);
            }

            power_management->cooling = true;
            power_management->voltage_ready = false;
            bool running = GLOBAL_STATE->ASIC_initalized;
            GLOBAL_STATE->ASIC_initalized = false;
            sys_module->overheat_mode = true;
            esp_err_t reset = asic_hold_reset_low();
            esp_err_t shutdown = VCORE_set_voltage(GLOBAL_STATE, 0.0f);
            nvs_config_set_bool(NVS_CONFIG_OVERHEAT_MODE, true);
            ESP_LOGW(TAG, "Entering safe mode: ASIC stopped until temperatures and fan control are back.");
            
            if (!running || reset != ESP_OK || shutdown != ESP_OK) break;
            // Only a real overheat lowers the stored settings. A fan command or
            // sensor read failure says nothing about the clocks: resume as before.
            const bool lower_settings = overheated;
            if (missing_temp && ++sensor_recoveries > SENSOR_RECOVERY_LIMIT) break;
            fan_fault_cycles = 0;
            // Note: ASIC temperature readings are invalid when ASIC is powered down (returns -1)
            // For 600-series boards that use ASIC thermal diode, we rely on VR temp and fixed cooling time
            // For boards with EMC internal temp sensor, readings remain valid
            bool asic_temp_valid = GLOBAL_STATE->DEVICE_CONFIG.emc_internal_temp || GLOBAL_STATE->DEVICE_CONFIG.TMP1075;
            int cooling_cycles = 0;
            const int MIN_COOLING_CYCLES = 6; // Minimum 30 seconds cooling
            
            while (power_management->fan_fault || power_management->vr_temp < 0 || cooling_cycles < MIN_COOLING_CYCLES || power_management->vr_temp >= VR_FAN_FULL_C) {
                vTaskDelay(5000 / portTICK_PERIOD_MS); // Wait 5 seconds
                cooling_cycles++;
                
                power_management->vr_temp = Power_get_vreg_temp(GLOBAL_STATE);
                
                // Only check ASIC temps if they're valid (not using ASIC thermal diode)
                if (asic_temp_valid) {
                    power_management->chip_temp_avg = Thermal_get_chip_temp(GLOBAL_STATE);
                    power_management->chip_temp2_avg = Thermal_get_chip_temp2(GLOBAL_STATE);
                    ESP_LOGW(TAG, "Safe mode active (cycle %d) - VR: %.1fC ASIC1: %.1fC ASIC2: %.1fC",
                             cooling_cycles, power_management->vr_temp, power_management->chip_temp_avg, power_management->chip_temp2_avg);
                    
                    // Continue if ASIC temps still too high
                    if (!isfinite(power_management->chip_temp_avg) || power_management->chip_temp_avg < 0 ||
                        power_management->chip_temp_avg > SAFE_TEMP || power_management->chip_temp2_avg > SAFE_TEMP ||
                        (GLOBAL_STATE->DEVICE_CONFIG.TMP1075 && (!isfinite(power_management->chip_temp2_avg) ||
                         power_management->chip_temp2_avg < 0))) {
                        cooling_cycles = 0; // Reset cycle count if still hot
                    }
                } else {
                    // For boards using ASIC thermal diode (600 series), rely on VR temp and time
                    ESP_LOGW(TAG, "Safe mode active (cycle %d/%d) - VR: %.1fC (ASIC temps unavailable while powered down)",
                             cooling_cycles, MIN_COOLING_CYCLES, power_management->vr_temp);
                }
            }
            ESP_LOGI(TAG, "Temperature normalized after %d cooling cycles. Reinitializing ASIC...", cooling_cycles);
            
            uint16_t recovery_voltage = last_core_voltage;
            float recovery_frequency = power_management->frequency_value;
            if (lower_settings) {
                recovery_voltage = fmaxf(asic_min_mv(&GLOBAL_STATE->DEVICE_CONFIG), last_core_voltage - 100);
                recovery_frequency = fmaxf(100, power_management->frequency_value - 100);
                if (recovery_frequency >= power_management->frequency_value) break;

                nvs_config_set_u16(NVS_CONFIG_ASIC_VOLTAGE, recovery_voltage);
                nvs_config_set_float(NVS_CONFIG_ASIC_FREQUENCY, recovery_frequency);
            }

            if (VCORE_set_voltage(GLOBAL_STATE, recovery_voltage / 1000.0f) != ESP_OK) break;
            vTaskDelay(pdMS_TO_TICKS(500));
            last_core_voltage = recovery_voltage;
            power_management->frequency_value = recovery_frequency;
            power_management->expected_hashrate = expected_hashrate(GLOBAL_STATE, recovery_frequency);
            uart_flush(UART_NUM_1);
            if ((lower_settings && (nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE) != recovery_voltage ||
                 fabsf(nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY) - recovery_frequency) >= 0.001f)) ||
                !asic_initialize(GLOBAL_STATE, ASIC_INIT_RECOVERY, 2000)) break;
            nvs_config_set_bool(NVS_CONFIG_OVERHEAT_MODE, false);
            power_management->voltage_ready = true;
            power_management->cooling = false;
            sensor_errors = 0; // Fresh readings get the same grace as at startup.
            continue;
        }

        float target;
        uint16_t mv = read_settings(GLOBAL_STATE, &target);
        if (!power_management->voltage_ready) {
            if (VCORE_set_voltage(GLOBAL_STATE, mv / 1000.0f) != ESP_OK) {
                ESP_LOGE(TAG, "Voltage setup failed, retrying");
                vTaskDelay(pdMS_TO_TICKS(POLL_RATE));
                continue;
            }
            last_core_voltage = mv;
            power_management->frequency_value = target;
            power_management->expected_hashrate = expected_hashrate(GLOBAL_STATE, target);
            vTaskDelay(pdMS_TO_TICKS(500));
            power_management->voltage_ready = true;
        } else if (GLOBAL_STATE->ASIC_initalized) {
            // NVS commits the two fields separately. Recheck a changed pair after a short delay.
            if (target != observed_target || mv != observed_mv) {
                observed_target = target;
                observed_mv = mv;
                vTaskDelay(pdMS_TO_TICKS(150));
                continue;
            }
            // Raise voltage before increasing clocks. Lower it only after the ramp succeeds.
            float current = power_management->frequency_value;
            if (mv > last_core_voltage || (mv < last_core_voltage && target == current)) {
                if (VCORE_set_voltage(GLOBAL_STATE, mv / 1000.0f) == ESP_OK) {
                    last_core_voltage = mv;
                    vTaskDelay(pdMS_TO_TICKS(500));
                    continue;
                }
                ESP_LOGE(TAG, "Voltage change failed, holding frequency");
            } else if (target != current) {
                // Return to temperature sampling after at most four aligned PLL steps.
                float next = fminf(current + 25, fmaxf(current - 25, target));
                if (ASIC_set_frequency(GLOBAL_STATE, next)) {
                    power_management->frequency_value = next;
                    power_management->expected_hashrate = expected_hashrate(GLOBAL_STATE, next);
                    VCORE_check_fault(GLOBAL_STATE);
                    continue;
                }
                power_management->frequency_value = last_programmed_frequency();
                power_management->expected_hashrate = expected_hashrate(GLOBAL_STATE, power_management->frequency_value);
                ESP_LOGE(TAG, "Frequency change failed, holding voltage");
            }
        }

        // Check for changing of overheat mode
        bool new_overheat_mode = nvs_config_get_bool(NVS_CONFIG_OVERHEAT_MODE);
        
        if (new_overheat_mode != sys_module->overheat_mode) {
            sys_module->overheat_mode = new_overheat_mode;
            ESP_LOGI(TAG, "Overheat mode updated to: %d", sys_module->overheat_mode);
        }

        VCORE_check_fault(GLOBAL_STATE);

        // looper:
        vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
    }

    GLOBAL_STATE->ASIC_initalized = false;
    asic_hold_reset_low();
    VCORE_set_voltage(GLOBAL_STATE, 0.0f);
    sys_module->asic_status = "Thermal shutdown - check cooling";
    ESP_LOGE(TAG, "Thermal recovery stopped, ASIC held in reset");
    vTaskDelete(NULL);
}
