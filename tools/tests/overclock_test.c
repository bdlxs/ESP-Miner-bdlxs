#include <assert.h>
#include <stdio.h>
#include "asic_limits.h"
#include "thermal/thermal_limits.h"
#include "frequency_transition_bmXX.h"
#include "pll.h"
#include "asic_work.h"

static float last;
static bool fail;
static bool program(float mhz)
{
    assert(fabsf(last - mhz) <= 6.25f);
    if (fail) return false;
    last = mhz;
    return true;
}

int main(void)
{
    assert(!thermal_shutdown(74.9f, -1, 104.9f));
    assert(thermal_shutdown(75, -1, 40));
    assert(thermal_shutdown(50, 75, 40));
    assert(thermal_shutdown(50, -1, 105));
    assert(!thermal_full_fan(false, 69, -1, 94));
    assert(thermal_full_fan(false, 70, -1, 40));
    assert(thermal_full_fan(false, 60, 70, 40));
    assert(thermal_full_fan(false, 60, -1, 95));
    assert(thermal_full_fan(true, 69, -1, 40));
    assert(thermal_full_fan(true, 60, -1, 91));
    assert(!thermal_full_fan(true, 67, -1, 90));
    for (size_t i = 0; i < sizeof(default_configs) / sizeof(*default_configs); i++) {
        const DeviceConfig *d = &default_configs[i];
        const AsicConfig *a = &d->family.asic;
        assert(asic_voltage_valid(d, a->default_voltage_mv));
        for (const uint16_t *v = a->voltage_options; *v; ++v) assert(asic_voltage_valid(d, *v));
        for (const uint16_t *f = a->frequency_options; *f; ++f) assert(asic_frequency_valid(*f));
        assert(!asic_voltage_valid(d, asic_min_mv(d) - 1));
        assert(!asic_voltage_valid(d, asic_max_mv(d) + 1));
        assert(!asic_voltage_valid(d, 1150.5));
        assert(!asic_voltage_valid(d, NAN));

        // Valid settings are kept as stored.
        float mhz = 600; uint16_t mv = a->default_voltage_mv + 25;
        assert(asic_resolve_settings(d, &mhz, &mv) == ASIC_SETTINGS_STORED);
        assert(mhz == 600 && mv == a->default_voltage_mv + 25);
        // An out-of-range frequency alone keeps the stored voltage.
        mhz = 850; mv = a->default_voltage_mv + 25;
        assert(asic_resolve_settings(d, &mhz, &mv) == ASIC_SETTINGS_DEFAULT_FREQUENCY);
        assert(mhz == a->default_frequency_mhz && mv == a->default_voltage_mv + 25);
        // An untrusted voltage resets both: the stored frequency may need it.
        mhz = 600; mv = asic_max_mv(d) + 100;
        assert(asic_resolve_settings(d, &mhz, &mv) == ASIC_SETTINGS_DEFAULTS);
        assert(mhz == a->default_frequency_mhz && mv == a->default_voltage_mv);
        mhz = NAN; mv = 0;
        assert(asic_resolve_settings(d, &mhz, &mv) == ASIC_SETTINGS_DEFAULTS);
        assert(mhz == a->default_frequency_mhz && mv == a->default_voltage_mv);
    }
    // Register 0x10 follows the clock (upstream formula); 0 for nonsense input.
    assert(asic_hash_counting_number(600, 1, 128) == 698782);
    assert(asic_hash_counting_number(600, 4, 128) == 174494);
    assert(asic_hash_counting_number(525, 1, 128) > asic_hash_counting_number(600, 1, 128));
    assert(asic_hash_counting_number(0, 1, 128) == 0 && asic_hash_counting_number(600, 0, 128) == 0);
    // 3 rolled bits leave about 53 ms of work at 600 MHz, a full mask minutes.
    double narrow = asic_job_timeout_ms(600, 1, 2040, 128, 0x0000e000);
    assert(narrow > 53 && narrow < 53.2);
    assert(asic_job_timeout_ms(600, 1, 2040, 128, 0x1fffe000) > 200000);
    assert(asic_job_timeout_ms(600, 1, 2040, 128, 0) == narrow);
    assert(asic_job_timeout_ms(0, 1, 2040, 128, 0x0000e000) == 0);

    // A narrow version mask makes the BM1370 report the same nonce again and again, and a
    // pool resending a job makes it redo the same work under another chip job id: submit once.
    asic_share_filter filter = {0};
    assert(asic_share_filter_first(&filter, 0x12345678, 0x20002000));
    assert(!asic_share_filter_first(&filter, 0x12345678, 0x20002000));
    assert(asic_share_filter_first(&filter, 0x12345678, 0x20004000)); // other version
    assert(asic_share_filter_first(&filter, 0x12345679, 0x20002000)); // other nonce
    for (uint32_t i = 0; i < ASIC_SHARE_FILTER_SIZE; i++) assert(asic_share_filter_first(&filter, i, 0));
    assert(asic_share_filter_first(&filter, 0x12345678, 0x20002000)); // evicted by newer shares
    assert(!asic_share_filter_first(&filter, ASIC_SHARE_FILTER_SIZE - 1, 0));

    uint8_t fb, ref, p1, p2;
    float actual;
    const int limits[][2] = {{60,200}, {144,235}, {160,239}};
    for (size_t i = 0; i < 3; i++) {
        for (float f = 56.25f; f <= 800; f += 6.25f) {
            assert(pll_get_parameters(f, limits[i][0], limits[i][1], &fb, &ref, &p1, &p2, &actual));
            assert(ref && p1 > p2 && p2 && fabsf(actual - f) <= 3.125f);
        }
    }
    assert(!pll_get_parameters(NAN, 160, 239, &fb, &ref, &p1, &p2, &actual));
    assert(!pll_get_parameters(1, 160, 239, &fb, &ref, &p1, &p2, &actual));
    assert(!do_frequency_transition(INFINITY, program));
    assert(!do_frequency_transition(99, program));
    assert(!do_frequency_transition(801, program));
    last = 50;
    assert(do_frequency_transition(625, program) && last == 625);
    fail = true;
    assert(!do_frequency_transition(525, program) && last == 625);
    assert(last_programmed_frequency() == 625);
    fail = false;
    assert(do_frequency_transition(525.5f, program) && last == 525.5f);
    reset_frequency_transition();
    last = 50;
    assert(do_frequency_transition(525.5f, program) && last == 525.5f);
    puts("Board presets, PLL, frequency ramp, retry and reset passed");
}
