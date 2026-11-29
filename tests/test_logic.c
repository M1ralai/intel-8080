#include <assert.h>
#include <stdio.h>
#include "logic.h"
#include "alu.h"
#include "bus.h"

int main(void)
{
    unsigned a, b;
    value x = unknown_value();
    value z = value_and(x, known_value(0), 8);
    assert(z.known == 255 && z.bits == 0);
    z = value_or(x, known_value(255), 8);
    assert(z.known == 255 && z.bits == 255);
    for (a = 0; a < 256; ++a) {
        for (b = 0; b < 256; ++b) {
            struct alu_result r = alu_run(ALU_ADD, known_value(a), known_value(b), known_value(2));
            unsigned sum = a + b;
            assert(r.result.known == 255 && r.result.bits == (sum & 255));
            assert((r.flags.bits & FLAG_C) == (sum > 255));
            assert(!!(r.flags.bits & FLAG_AC) == (((a & 15) + (b & 15)) > 15));
            r = alu_run(ALU_SUB, known_value(a), known_value(b), known_value(2));
            assert(r.result.known == 255 && r.result.bits == ((a - b) & 255));
            assert((r.flags.bits & FLAG_C) == (a < b));
            assert(!!(r.flags.bits & FLAG_AC) == ((a & 15) >= (b & 15)));
        }
    }
    {
        struct machine_bus bus;
        bus_clear(&bus);
        assert(bus.drive_mask == 0);
        bus_drive(&bus, known_value(0x55), 255, 1);
        bus_drive(&bus, known_value(0x54), 255, 2);
        assert(bus.conflict_mask == 1);
        assert(bus.value.known == 254);
        assert(bus.value.bits == 0x54);
    }
    {
        struct alu_result r = alu_run(ALU_DAA, known_value(0x9a), known_value(0), known_value(2));
        assert(r.result.bits == 0 && r.result.known == 255);
        assert((r.flags.bits & (FLAG_C | FLAG_AC | FLAG_Z | FLAG_P)) == (FLAG_C | FLAG_AC | FLAG_Z | FLAG_P));
    }
    puts("logic/ALU/bus: passed");
    return 0;
}
