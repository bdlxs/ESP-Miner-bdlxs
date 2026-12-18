// Decode Bitcoin compact targets. Reject negative, zero and >256-bit values.
export fn compact_mantissa(bits: u32) u32 {
    const size = bits >> 24;
    const word = bits & 0x7fffff;
    if (bits & 0x800000 != 0 or size > 34 or
        (size > 33 and word > 0xff) or (size > 32 and word > 0xffff)) return 0;
    if (size < 3) return word >> @intCast(8 * (3 - size));
    return word;
}

test "compact boundaries" {
    const expect = @import("std").testing.expect;
    try expect(compact_mantissa(0x1d00ffff) == 65535);
    try expect(compact_mantissa(0x01810000) == 0);
    try expect(compact_mantissa(0x0100ffff) == 0);
    try expect(compact_mantissa(0x02012345) == 0x123);
    try expect(compact_mantissa(0x220000ff) == 255);
    try expect(compact_mantissa(0x22000100) == 0);
    try expect(compact_mantissa(0x21010000) == 0);
    try expect(compact_mantissa(0x23000001) == 0);
}
