#ifndef INTEL8080_CPU_H
#define INTEL8080_CPU_H
#include "logic.h"
#include "alu.h"
#include "opcode.h"

enum address_source { ADDR_PC, ADDR_HL, ADDR_BC, ADDR_DE, ADDR_SP, ADDR_SP_NEXT, ADDR_PUSH, ADDR_WZ, ADDR_WZ_NEXT, ADDR_PORT };
enum transfer_action { TRANSFER_NONE, TRANSFER_FETCH, TRANSFER_TEMP, TRANSFER_WZ_LOW,
    TRANSFER_WZ_HIGH, TRANSFER_REG, TRANSFER_PAIR_LOW, TRANSFER_PAIR_HIGH,
    TRANSFER_ALU, TRANSFER_MODIFY, TRANSFER_POP_LOW, TRANSFER_POP_HIGH,
    TRANSFER_RETURN_LOW, TRANSFER_RETURN_HIGH, TRANSFER_INPUT };
enum data_source { DATA_TEMP, DATA_A, DATA_REG, DATA_L, DATA_H, DATA_PUSH_HIGH,
    DATA_PUSH_LOW, DATA_PC_HIGH, DATA_PC_LOW };
struct cpu_cycle {
    enum machine_cycle kind;
    enum address_source address;
    enum transfer_action transfer;
    enum data_source data;
    uint8_t states;
};
struct cpu {
    value r[8], flags, pc, sp, instruction, temp, wz, internal_bus;
    value alu_left, alu_right, alu_result, pending_a, pending_flags;
    value address, output, target, saved_pair;
    struct opcode decoded;
    struct cpu_cycle cycles[5];
    uint64_t instructions;
    uint8_t cycle_count, index, t, opcode, opcode_known, planned, taken;
    uint8_t sync, dbin, wr_n, wait, hlda, inte, halted, status;
    uint8_t address_drive, data_drive, reset_active, reset_latch, reset_count, started;
    uint8_t hold_latch, hold_freeze, interrupt_latch, interrupt_cycle, ei_delay;
    uint8_t pending_alu, alu_active, alu_operation, target_valid, write_pending;
    uint8_t instruction_done, reset_event;
};
void cpu_init(struct cpu *cpu);
enum machine_error cpu_edge(struct cpu *cpu, enum machine_edge edge,
    const struct machine_inputs *inputs, value bus);
int cpu_is_read(enum machine_cycle cycle);
int cpu_is_write(enum machine_cycle cycle);
#endif
