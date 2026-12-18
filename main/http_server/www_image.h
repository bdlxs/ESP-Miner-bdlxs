#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Image geometry from ESP-IDF spiffsgen.py: 4 KiB blocks, 256-byte pages,
// 16-bit object IDs, length-dependent magic and unaligned index headers.
static inline bool www_image_valid(const uint8_t *image, size_t size)
{
    if (!image || !size || size % 4096) return false;
    bool index = false, version = false;
    for (size_t block = 0; block < size; block += 4096) {
        uint16_t magic = (uint16_t)(0x20140529u ^ 256u ^ ((size - block) / 4096));
        if (image[block + 252] != (uint8_t)magic || image[block + 253] != (magic >> 8)) return false;
        for (size_t page = block + 256; page < block + 4096; page += 256) {
            const uint8_t *header = image + page;
            // Only the first index page of a file carries its name.
            if (!(header[1] & 0x80) || header[2] || header[3] || header[12] != 1) continue;
            const uint8_t *name = header + 13;
            if (!memcmp(name, "/index.html.gz", sizeof("/index.html.gz")) ||
                !memcmp(name, "/index.html", sizeof("/index.html"))) index = true;
            if (!memcmp(name, "/version.txt", sizeof("/version.txt"))) version = true;
        }
    }
    return index && version;
}
