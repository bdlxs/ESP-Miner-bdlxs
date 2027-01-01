#pragma once
#include <math.h>
#include "device_config.h"

// Use the existing BAP control envelope, the regulator's minimum output
// per voltage domain, and the higher factory presets on BM1397.
static inline unsigned asic_min_mv(const DeviceConfig *device)
{
    if (!device->TPS546) return 700;
    const unsigned domains = device->family.voltage_domains;
    if (!domains) return UINT16_MAX;
    unsigned min_output = (device->family.id == HEX || device->family.id == SUPRA_HEX) ? 2500 : 1000;
    unsigned per_domain = (min_output + domains - 1) / domains;
    return per_domain < 700 ? 700 : per_domain;
}

static inline unsigned asic_max_mv(const DeviceConfig *device)
{
    return device->family.asic.id == BM1397 ? 1500 : 1400;
}

static inline bool asic_voltage_valid(const DeviceConfig *device, double mv)
{
    return isfinite(mv) && mv >= asic_min_mv(device) && mv <= asic_max_mv(device) && mv == trunc(mv);
}

static inline bool asic_frequency_valid(double mhz)
{
    return isfinite(mhz) && mhz >= 100 && mhz <= 800;
}

typedef enum {
    ASIC_SETTINGS_STORED,
    ASIC_SETTINGS_DEFAULT_FREQUENCY,
    ASIC_SETTINGS_DEFAULTS,
} asic_settings_source;

// Replaces stored settings that are outside the limits. A bad frequency alone keeps
// the stored voltage. An untrusted voltage resets both: the stored frequency may
// depend on it to run stably.
static inline asic_settings_source asic_resolve_settings(const DeviceConfig *device, float *mhz, uint16_t *mv)
{
    const AsicConfig *asic = &device->family.asic;
    if (!asic_voltage_valid(device, *mv)) {
        *mhz = asic->default_frequency_mhz;
        *mv = asic->default_voltage_mv;
        return ASIC_SETTINGS_DEFAULTS;
    }
    if (!asic_frequency_valid(*mhz)) {
        *mhz = asic->default_frequency_mhz;
        return ASIC_SETTINGS_DEFAULT_FREQUENCY;
    }
    return ASIC_SETTINGS_STORED;
}
