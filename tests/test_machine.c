#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "machine.h"

static struct machine_inputs inputs;
static machine *prepare(const uint8_t *rom, size_t size)
{
    machine *m = NULL;
    struct machine_memory_region r = { 0, 0x1000, MACHINE_ROM, 0 };
    unsigned i;
    assert(machine_create(&m) == MACHINE_OK);
    assert(machine_map_memory(m, &r) == MACHINE_OK);
    assert(machine_map_memory(m, &r) == MACHINE_OVERLAP);
    assert(machine_load_rom(m, 0, rom, size) == MACHINE_OK);
    r.address = 0x1000; r.size = 0xf000; r.kind = MACHINE_RAM;
    assert(machine_map_memory(m, &r) == MACHINE_OK);
    memset(&inputs, 0, sizeof(inputs)); inputs.ready = 1; inputs.reset = 1;
    assert(machine_set_inputs(m, &inputs) == MACHINE_OK);
    for (i = 0; i < 16; ++i) assert(machine_step(m) == MACHINE_OK);
    inputs.reset = 0; assert(machine_set_inputs(m, &inputs) == MACHINE_OK);
    return m;
}
static struct machine_snapshot run(machine *m)
{
    struct machine_snapshot s;
    unsigned n;
    for (n = 0; n < 10000; ++n) {
        enum machine_error err = machine_step(m);
        if (err) { machine_observe(m,&s); fprintf(stderr,"step: %s pc=%04x known=%04x edge=%u t=%u cycle=%u op=%02x count=%llu\n", machine_error_string(err),s.pc.bits,s.pc.known,s.next_edge,s.tstate,s.cycle,s.opcode,(unsigned long long)s.instructions); assert(!err); }
        assert(machine_observe(m, &s) == MACHINE_OK);
        if (s.halted) return s;
    }
    assert(!"timeout"); return s;
}
int main(void)
{
    const uint8_t rom[] = { 0x31,0,0x80, 0x3e,0x29, 0xc6,0x13, 0x27,
                            0x32,0,0x20, 0x21,0,0x20, 0x34, 0x46, 0x76 };
    machine *m = prepare(rom, sizeof(rom));
    struct machine_snapshot s = run(m);
    machine_value cell;
    assert(s.a.bits == 0x42 && s.a.known == 255);
    assert(s.b.bits == 0x43 && s.b.known == 255);
    assert(s.sp.bits == 0x8000 && s.sp.known == 65535);
    assert(machine_peek(m, 0x2000, &cell) == MACHINE_OK && cell.bits == 0x43);
    assert(machine_load_rom(m, 0, rom, sizeof(rom)) == MACHINE_LOCKED);
    machine_destroy(m);
    puts("machine: passed");
    return 0;
}
