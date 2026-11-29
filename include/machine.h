#ifndef INTEL8080_MACHINE_H
#define INTEL8080_MACHINE_H

#include <stddef.h>
#include <stdint.h>
#include "config.h"

typedef struct machine machine;

typedef struct machine_value {
    uint16_t bits;
    uint16_t known;
} machine_value;

enum machine_error {
    MACHINE_OK, MACHINE_INVALID, MACHINE_NOMEM, MACHINE_OVERLAP,
    MACHINE_LOCKED, MACHINE_UNMAPPED, MACHINE_READ_ONLY,
    MACHINE_INDETERMINATE, MACHINE_OVERFLOW
};

enum machine_memory_kind { MACHINE_RAM, MACHINE_ROM, MACHINE_EXTERNAL };
struct machine_memory_region {
    uint16_t address;
    uint32_t size;
    enum machine_memory_kind kind;
    unsigned device; /* External device ID, 1..MACHINE_MAX_DRIVERS. */
};
struct machine_io_region { unsigned first, count, device; };

struct machine_driver {
    machine_value value;
    uint8_t drive_mask; /* Zero releases all eight lines. */
};
struct machine_inputs {
    uint8_t reset, ready, hold, interrupt;
    struct machine_driver devices[MACHINE_MAX_DRIVERS];
};
struct machine_bus {
    machine_value value;
    uint16_t drive_mask, conflict_mask;
    uint32_t drivers;
};

enum machine_edge { MACHINE_PHI1_RISE, MACHINE_PHI1_FALL,
                    MACHINE_PHI2_RISE, MACHINE_PHI2_FALL };
enum machine_cycle { MACHINE_FETCH, MACHINE_MEMORY_READ, MACHINE_MEMORY_WRITE,
                     MACHINE_STACK_READ, MACHINE_STACK_WRITE, MACHINE_INPUT,
                     MACHINE_OUTPUT, MACHINE_INTERRUPT, MACHINE_INTERNAL,
                     MACHINE_HALT };
enum machine_event_kind { MACHINE_EVENT_READ, MACHINE_EVENT_WRITE,
                          MACHINE_EVENT_INSTRUCTION, MACHINE_EVENT_RESET };
struct machine_event {
    enum machine_event_kind kind;
    enum machine_cycle cycle;
    machine_value address, data;
    unsigned device;
};
struct machine_snapshot {
    uint64_t edges, tstates, time_ns, instructions;
    enum machine_edge next_edge;
    uint8_t phi1, phi2, tstate, cycle_index;
    enum machine_cycle cycle;
    machine_value a, b, c, d, e, h, l, flags, pc, sp;
    machine_value instruction, temporary, wz, internal_bus;
    machine_value alu_left, alu_right, alu_result;
    uint8_t alu_operation, alu_active;
    uint8_t opcode_known, opcode;
    uint8_t sync, dbin, wr_n, wait, hlda, inte, halted, reset_active;
    uint8_t status;
    struct machine_bus address_bus, data_bus;
    unsigned event_count;
    struct machine_event events[MACHINE_MAX_EVENTS];
};

/* Creation does not execute reset. Assert RESET and step at least three
 * complete clock periods, then release it. Each instance owns its state. */
enum machine_error machine_create(machine **out);
void machine_destroy(machine *m);
enum machine_error machine_map_memory(machine *m, const struct machine_memory_region *region);
enum machine_error machine_map_io(machine *m, const struct machine_io_region *region);
enum machine_error machine_load_rom(machine *m, uint16_t address, const uint8_t *bytes, size_t length);
enum machine_error machine_set_inputs(machine *m, const struct machine_inputs *inputs);
enum machine_error machine_step(machine *m);
enum machine_error machine_observe(const machine *m, struct machine_snapshot *out);
/* Side-effect-free inspection of native memory; does not perform a bus read. */
enum machine_error machine_peek(const machine *m, uint16_t address, machine_value *out);
const char *machine_error_string(enum machine_error error);

#endif
