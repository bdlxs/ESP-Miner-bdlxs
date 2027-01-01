#include <string.h>
#include "INA260.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "fan_controller_task.h"
#include "math.h"
#include "mining.h"
#include "nvs_config.h"
#include "serial.h"
#include "TPS546.h"
#include "vcore.h"
#include "thermal.h"
#include "PID.h"
#include "power.h"
#include "asic.h"

#define EPSILON 0.0001f
#define POLL_TIME_MS 100
#define LOG_TIME_MS 2000
#define RPM_TIME_MS 1000

#define PID_P 3.0
#define PID_I 0.1
#define PID_D 1.0

static const char * TAG = "fan_controller";

static void apply_fan(GlobalState *state, float percent)
{
    PowerManagementModule *pm = &state->POWER_MANAGEMENT_MODULE;
    if (!pm->fan_fault && fabsf(pm->fan_perc - percent) <= EPSILON) return;
    if (Thermal_set_fan_percent(&state->DEVICE_CONFIG, percent / 100.0f) != ESP_OK) {
        if (!pm->fan_fault) ESP_LOGE(TAG, "Fan command failed, retrying at full speed");
        pm->fan_fault = true;
        return;
    }
    pm->fan_perc = percent;
    pm->fan_fault = false;
}

void FAN_CONTROLLER_task(void * pvParameters)
{
    ESP_LOGI(TAG, "Starting");

    PIDController pid = {0};

    float pid_input = 0;
    float pid_output = 0;
    float pid_setPoint = nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET);
    uint16_t pid_output_min = UINT16_MAX;
    int log_counter = 0;
    int rpm_counter = RPM_TIME_MS;

    GlobalState * GLOBAL_STATE = (GlobalState *) pvParameters;

    PowerManagementModule * power_management = &GLOBAL_STATE->POWER_MANAGEMENT_MODULE;

    // Initialize PID controller with pid_d_startup and PID_REVERSE directly
    pid_init(&pid, &pid_input, &pid_output, &pid_setPoint, PID_P, PID_I, PID_D, PID_P_ON_E, PID_REVERSE);
    pid_set_sample_time(&pid, POLL_TIME_MS); // Sample time in ms
    pid_set_mode(&pid, AUTOMATIC);        // This calls pid_initialize() internally

    ESP_LOGI(TAG, "P:%.1f I:%.1f D:%.1f", pid.dispKp, pid.dispKi, pid.dispKd);

    TickType_t taskWakeTime = xTaskGetTickCount();

    while (1) {
        if (power_management->thermal_boost || power_management->fan_fault || power_management->cooling || nvs_config_get_bool(NVS_CONFIG_OVERHEAT_MODE)) {
            apply_fan(GLOBAL_STATE, 100);
        } else {
            //enable the PID auto control for the FAN if set
            if (nvs_config_get_bool(NVS_CONFIG_AUTO_FAN_SPEED)) {

                // Refresh PID setpoint from NVS in case it was changed via API
                pid_setPoint = nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET);

                uint16_t new_pid_output_min = nvs_config_get_u16(NVS_CONFIG_MIN_FAN_SPEED);
                if (pid_output_min != new_pid_output_min) {
                    pid_output_min = new_pid_output_min;
                    pid_set_output_limits(&pid, pid_output_min, 100);
                }

                if (power_management->chip_temp_avg >= 0) { // Ignore invalid temperature readings (-1)
                    if (power_management->chip_temp2_avg > power_management->chip_temp_avg) {
                        pid_input = power_management->chip_temp2_avg;
                    } else {
                        pid_input = power_management->chip_temp_avg;
                    }
                    
                    pid_compute(&pid);
                    // Clamp PID output to valid range to prevent overshoot above 100%
                    if (pid_output > 100) pid_output = 100;
                    if (pid_output < 0) pid_output = 0;
                    // Uncomment for debugging PID output directly after compute
                    // ESP_LOGD(TAG, "DEBUG: PID raw output: %.2f%%, Input: %.1f, SetPoint: %.1f", pid_output, pid_input, pid_setPoint);

                    apply_fan(GLOBAL_STATE, pid_output);

                    log_counter += POLL_TIME_MS;
                    if (log_counter >= LOG_TIME_MS) {
                        log_counter -= LOG_TIME_MS;
                        ESP_LOGI(TAG, "Temp: %.1f °C, SetPoint: %.1f °C, Output: %.1f%%", pid_input, pid_setPoint, pid_output);
                    }
                } else {
                    apply_fan(GLOBAL_STATE, 70);
                }
            } else { // Manual fan speed
                uint16_t fan_perc = nvs_config_get_u16(NVS_CONFIG_MANUAL_FAN_SPEED);
                if (fan_perc > 100) fan_perc = 100;
                apply_fan(GLOBAL_STATE, fan_perc);
            }
        }

        // Display only: reading it on every pass kept the I2C bus of the temperature
        // and voltage sensors busy for nothing.
        rpm_counter += POLL_TIME_MS;
        if (rpm_counter >= RPM_TIME_MS) {
            rpm_counter = 0;
            power_management->fan_rpm = Thermal_get_fan_speed(&GLOBAL_STATE->DEVICE_CONFIG);
            power_management->fan2_rpm = Thermal_get_fan2_speed(&GLOBAL_STATE->DEVICE_CONFIG);
        }

        vTaskDelayUntil(&taskWakeTime, POLL_TIME_MS / portTICK_PERIOD_MS);
    }
}
