#include "statistics_json.h"
#include "statistics_task.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// The labels and values must stay in the same order, independent of query order.
static const char *const labels[] = {
    "hashrate", "hashrate_1m", "hashrate_10m", "hashrate_1h", "errorPercentage",
    "asicTemp", "vrTemp", "asicVoltage", "voltage", "power", "current",
    "fanSpeed", "fanRpm", "fan2Rpm", "wifiRssi", "freeHeap", "responseTime"
};
enum { COLUMN_COUNT = sizeof(labels) / sizeof(labels[0]) };
_Static_assert(COLUMN_COUNT <= 32, "column mask overflow");

uint32_t statistics_columns(char *columns)
{
    uint32_t mask = 0;
    char *state = NULL;
    for (char *key = strtok_r(columns, ",", &state); key; key = strtok_r(NULL, ",", &state)) {
        for (unsigned i = 0; i < COLUMN_COUNT; i++) {
            if (!strcmp(key, labels[i])) mask |= UINT32_C(1) << i;
        }
    }
    return mask;
}

bool statistics_json(char *buf, size_t capacity, uint32_t mask, uint64_t now,
                     statistics_sink send, void *ctx)
{
    // One header or one row always fits in 1 KiB (17 numbers plus timestamp).
    if (capacity < 1024) return false;
    if (!mask) mask = UINT32_MAX;
    size_t used = 0;
#define APPEND(...) do { \
    int n = snprintf(buf + used, capacity - used, __VA_ARGS__); \
    if (n < 0 || (size_t)n >= capacity - used) return false; \
    used += (size_t)n; \
} while (0)
    APPEND("{\"currentTimestamp\":%" PRIu64 ",\"labels\":[", now);
    for (unsigned i = 0; i < COLUMN_COUNT; i++) {
        if (mask & (UINT32_C(1) << i)) APPEND("\"%s\",", labels[i]);
    }
    APPEND("\"timestamp\"],\"statistics\":[");
    struct StatisticsData row;
    for (uint16_t index = 0; getStatisticData(index, &row); index++) {
        // getStatisticData releases the ring lock before any network I/O.
        if (capacity - used < 1024) {
            if (!send(ctx, buf, used)) return false;
            used = 0;
        }
        const double values[] = {
            row.hashrate, row.hashrate_1m, row.hashrate_10m, row.hashrate_1h, row.errorPercentage,
            row.chipTemperature, row.vrTemperature, row.coreVoltageActual, row.voltage, row.power,
            row.current, row.fanSpeed, row.fanRPM, row.fan2RPM, row.wifiRSSI, row.freeHeap, row.responseTime
        };
        _Static_assert(sizeof(values) / sizeof(values[0]) == COLUMN_COUNT, "missing statistics value");
        APPEND("%s[", index ? "," : "");
        for (unsigned i = 0; i < COLUMN_COUNT; i++) {
            if (!(mask & (UINT32_C(1) << i))) continue;
            double v = values[i];
            if (!isfinite(v)) APPEND("null,");
            else if (v >= INT32_MIN && v <= INT32_MAX && v == (int32_t)v) APPEND("%" PRId32 ",", (int32_t)v);
            else APPEND("%.15g,", round(v * 1e7) / 1e7);
        }
        APPEND("%" PRIu64 "]", row.timestamp);
    }
    APPEND("]}");
#undef APPEND
    return send(ctx, buf, used);
}
