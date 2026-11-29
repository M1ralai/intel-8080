#include <string.h>
#include "cpu.h"

int cpu_is_read(enum machine_cycle c)
{
    return c == MACHINE_FETCH || c == MACHINE_MEMORY_READ || c == MACHINE_STACK_READ || c == MACHINE_INPUT || c == MACHINE_INTERRUPT;
}
int cpu_is_write(enum machine_cycle c)
{
    return c == MACHINE_MEMORY_WRITE || c == MACHINE_STACK_WRITE || c == MACHINE_OUTPUT;
}
static value pair(const struct cpu *c, unsigned n)
{
    if (n == 3) return c->sp;
    return value_join(c->r[n*2], c->r[n*2+1]);
}
static void set_pair(struct cpu *c, unsigned n, value v)
{
    if (n == 3) c->sp = v;
    else { c->r[n*2] = value_high(v); c->r[n*2+1] = value_low(v); }
}
static void cycle(struct cpu *c, enum machine_cycle kind, enum address_source address,
                  enum transfer_action transfer, enum data_source data, unsigned states)
{
    struct cpu_cycle *q = &c->cycles[c->cycle_count++];
    q->kind = c->interrupt_cycle && kind == MACHINE_MEMORY_READ && address == ADDR_PC ? MACHINE_INTERRUPT : kind; q->address = address; q->transfer = transfer;
    q->data = data; q->states = (uint8_t)states;
}
static void begin_fetch(struct cpu *c)
{
    c->cycle_count = 0; c->index = 0; c->t = 1; c->planned = 0;
    c->opcode_known = 0;
    cycle(c, c->interrupt_cycle ? MACHINE_INTERRUPT : MACHINE_FETCH, ADDR_PC,
          TRANSFER_FETCH, DATA_TEMP, 4);
}
void cpu_init(struct cpu *c)
{
    memset(c, 0, sizeof(*c));
    c->wr_n = 1;
    c->flags.bits = 2; c->flags.known = 0x2a;
    begin_fetch(c);
}
static void apply_reset(struct cpu *c)
{
    c->pc = known_value(0); c->inte = 0; c->ei_delay = 0;
    c->halted = 0; c->hlda = 0; c->hold_latch = 0; c->hold_freeze = 0;
    c->interrupt_latch = 0; c->interrupt_cycle = 0; c->target_valid = 0;
    c->pending_alu = 0; c->write_pending = 0; c->alu_active = 0;
    c->sync = 0; c->dbin = 0; c->wr_n = 1; c->wait = 0;
    c->address_drive = 0; c->data_drive = 0; c->started = 1;
    begin_fetch(c);
}
static enum machine_error condition(struct cpu *c)
{
    static const unsigned bits[] = { FLAG_Z, FLAG_C, FLAG_P, FLAG_S };
    unsigned bit = bits[c->decoded.condition >> 1];
    if (!(c->flags.known & bit)) return MACHINE_INDETERMINATE;
    c->taken = !!(c->flags.bits & bit) == (c->decoded.condition & 1);
    return MACHINE_OK;
}
static void arithmetic(struct cpu *c, unsigned op, value right, int delayed)
{
    struct alu_result result;
    c->alu_left = c->r[7]; c->alu_right = right; c->alu_operation = (uint8_t)op; c->alu_active = 1;
    result = alu_run((enum alu_operation)op, c->r[7], right, c->flags);
    c->alu_result = result.result; c->internal_bus = right;
    if (delayed) {
        c->pending_a = op == ALU_CMP ? c->r[7] : result.result;
        c->pending_flags = result.flags; c->pending_alu = 1;
    } else { if (op != ALU_CMP) c->r[7] = result.result; c->flags = result.flags; }
}
static void modify(struct cpu *c, value v)
{
    enum alu_operation op = c->decoded.operation == OP_INR ? ALU_INR : ALU_DCR;
    struct alu_result r = alu_run(op, v, known_value(1), c->flags);
    c->alu_left = v; c->alu_right = value_low(known_value(1));
    c->alu_result = r.result; c->alu_operation = (uint8_t)op; c->alu_active = 1;
    c->temp = r.result; c->flags = r.flags; c->internal_bus = v;
}
static enum machine_error plan(struct cpu *c)
{
    struct opcode d = c->decoded;
    enum machine_error err;
    c->planned = 1; c->taken = 1;
    if (d.operation == OP_JCOND || d.operation == OP_CCOND || d.operation == OP_RCOND) {
        err = condition(c); if (err) return err;
    }
    switch (d.operation) {
    case OP_LXI:
        cycle(c,MACHINE_MEMORY_READ,ADDR_PC,TRANSFER_PAIR_LOW,0,3);
        cycle(c,MACHINE_MEMORY_READ,ADDR_PC,TRANSFER_PAIR_HIGH,0,3); break;
    case OP_MVI:
        cycle(c,MACHINE_MEMORY_READ,ADDR_PC,d.dst == 6 ? TRANSFER_TEMP : TRANSFER_REG,0,3);
        if (d.dst == 6) cycle(c,MACHINE_MEMORY_WRITE,ADDR_HL,TRANSFER_NONE,DATA_TEMP,3);
        break;
    case OP_MOV:
        if (d.src == 6) cycle(c,MACHINE_MEMORY_READ,ADDR_HL,TRANSFER_REG,0,3);
        else if (d.dst == 6) { c->temp = c->r[d.src]; cycle(c,MACHINE_MEMORY_WRITE,ADDR_HL,TRANSFER_NONE,DATA_TEMP,3); }
        else c->temp = c->r[d.src];
        c->internal_bus = c->temp; break;
    case OP_LDAX: cycle(c,MACHINE_MEMORY_READ,d.pair ? ADDR_DE : ADDR_BC,TRANSFER_INPUT,0,3); break;
    case OP_STAX: cycle(c,MACHINE_MEMORY_WRITE,d.pair ? ADDR_DE : ADDR_BC,TRANSFER_NONE,DATA_A,3); break;
    case OP_LDA: case OP_STA: case OP_LHLD: case OP_SHLD:
    case OP_JMP: case OP_JCOND: case OP_CALL: case OP_CCOND:
        cycle(c,MACHINE_MEMORY_READ,ADDR_PC,TRANSFER_WZ_LOW,0,3);
        cycle(c,MACHINE_MEMORY_READ,ADDR_PC,TRANSFER_WZ_HIGH,0,3);
        if (d.operation == OP_LDA) cycle(c,MACHINE_MEMORY_READ,ADDR_WZ,TRANSFER_INPUT,0,3);
        if (d.operation == OP_STA) cycle(c,MACHINE_MEMORY_WRITE,ADDR_WZ,TRANSFER_NONE,DATA_A,3);
        if (d.operation == OP_LHLD) {
            cycle(c,MACHINE_MEMORY_READ,ADDR_WZ,TRANSFER_REG,0,3);
            cycle(c,MACHINE_MEMORY_READ,ADDR_WZ_NEXT,TRANSFER_REG,0,3);
        }
        if (d.operation == OP_SHLD) {
            cycle(c,MACHINE_MEMORY_WRITE,ADDR_WZ,TRANSFER_NONE,DATA_L,3);
            cycle(c,MACHINE_MEMORY_WRITE,ADDR_WZ_NEXT,TRANSFER_NONE,DATA_H,3);
        }
        if ((d.operation == OP_CALL || d.operation == OP_CCOND) && c->taken) {
            cycle(c,MACHINE_STACK_WRITE,ADDR_PUSH,TRANSFER_NONE,DATA_PC_HIGH,3);
            cycle(c,MACHINE_STACK_WRITE,ADDR_PUSH,TRANSFER_NONE,DATA_PC_LOW,3);
        }
        break;
    case OP_ALU:
        if (d.src == 6) cycle(c,MACHINE_MEMORY_READ,ADDR_HL,TRANSFER_ALU,0,3);
        else {
            value operand = c->r[d.src];
            if (d.src == 7 && (d.alu == ALU_XOR || d.alu == ALU_SUB || d.alu == ALU_CMP)) {
                /* The two inputs are the same signal, not independent Xs. */
                value original = c->r[7];
                c->r[7] = known_value(0); arithmetic(c,d.alu,known_value(0),1);
                c->r[7] = original; c->alu_left = original; c->alu_right = original;
                if (d.alu == ALU_CMP) c->pending_a = original;
            } else arithmetic(c,d.alu,operand,1);
        }
        break;
    case OP_ALUI: cycle(c,MACHINE_MEMORY_READ,ADDR_PC,TRANSFER_ALU,0,3); break;
    case OP_INR: case OP_DCR:
        if (d.dst == 6) {
            cycle(c,MACHINE_MEMORY_READ,ADDR_HL,TRANSFER_MODIFY,0,3);
            cycle(c,MACHINE_MEMORY_WRITE,ADDR_HL,TRANSFER_NONE,DATA_TEMP,3);
        } else modify(c,c->r[d.dst]);
        break;
    case OP_PUSH:
        c->saved_pair = d.pair == 3 ? value_join(c->r[7],c->flags) : pair(c,d.pair);
        cycle(c,MACHINE_STACK_WRITE,ADDR_PUSH,TRANSFER_NONE,DATA_PUSH_HIGH,3);
        cycle(c,MACHINE_STACK_WRITE,ADDR_PUSH,TRANSFER_NONE,DATA_PUSH_LOW,3); break;
    case OP_POP:
        cycle(c,MACHINE_STACK_READ,ADDR_SP,TRANSFER_POP_LOW,0,3);
        cycle(c,MACHINE_STACK_READ,ADDR_SP,TRANSFER_POP_HIGH,0,3); break;
    case OP_RET: case OP_RCOND:
        if (c->taken) {
            cycle(c,MACHINE_STACK_READ,ADDR_SP,TRANSFER_RETURN_LOW,0,3);
            cycle(c,MACHINE_STACK_READ,ADDR_SP,TRANSFER_RETURN_HIGH,0,3);
        }
        break;
    case OP_RST:
        c->wz = known_value(c->opcode & 0x38);
        cycle(c,MACHINE_STACK_WRITE,ADDR_PUSH,TRANSFER_NONE,DATA_PC_HIGH,3);
        cycle(c,MACHINE_STACK_WRITE,ADDR_PUSH,TRANSFER_NONE,DATA_PC_LOW,3); break;
    case OP_IN: case OP_OUT:
        cycle(c,MACHINE_MEMORY_READ,ADDR_PC,TRANSFER_TEMP,0,3);
        cycle(c,d.operation == OP_IN ? MACHINE_INPUT : MACHINE_OUTPUT,ADDR_PORT,
              d.operation == OP_IN ? TRANSFER_INPUT : TRANSFER_NONE,DATA_A,3); break;
    case OP_XTHL:
        c->saved_pair = pair(c,2);
        cycle(c,MACHINE_STACK_READ,ADDR_SP,TRANSFER_WZ_LOW,0,3);
        cycle(c,MACHINE_STACK_READ,ADDR_SP_NEXT,TRANSFER_WZ_HIGH,0,3);
        cycle(c,MACHINE_STACK_WRITE,ADDR_SP_NEXT,TRANSFER_NONE,DATA_PUSH_HIGH,3);
        cycle(c,MACHINE_STACK_WRITE,ADDR_SP,TRANSFER_NONE,DATA_PUSH_LOW,5); break;
    case OP_DAD:
        cycle(c,MACHINE_INTERNAL,ADDR_HL,TRANSFER_NONE,0,3);
        cycle(c,MACHINE_INTERNAL,ADDR_HL,TRANSFER_NONE,0,3); break;
    case OP_HALT: cycle(c,MACHINE_HALT,ADDR_PC,TRANSFER_NONE,0,3); break;
    case OP_ROT: arithmetic(c,ALU_RLC+d.alu,known_value(0),1); break;
    case OP_DAA: arithmetic(c,ALU_DAA,known_value(0),0); break;
    case OP_CMA: c->r[7] = value_not(c->r[7],8); c->internal_bus = c->r[7]; break;
    case OP_STC: c->flags.bits |= FLAG_C; c->flags.known |= FLAG_C; break;
    case OP_CMC: c->flags.bits ^= c->flags.known & FLAG_C; break;
    case OP_DI: c->inte = 0; c->ei_delay = 0; break;
    case OP_EI: c->inte = 1; c->ei_delay = 2; break;
    case OP_XCHG: { value tmp = pair(c,1); set_pair(c,1,pair(c,2)); set_pair(c,2,tmp); break; }
    default: break;
    }
    return MACHINE_OK;
}
static value address(struct cpu *c, const struct cpu_cycle *q)
{
    switch (q->address) {
    case ADDR_PC: return c->target_valid && c->index == 0 ? c->target : c->pc;
    case ADDR_HL: return pair(c,2);
    case ADDR_BC: return pair(c,0);
    case ADDR_DE: return pair(c,1);
    case ADDR_SP: return c->sp;
    case ADDR_SP_NEXT: return value_inc(c->sp,1);
    case ADDR_PUSH: return c->sp;
    case ADDR_WZ: return c->wz;
    case ADDR_WZ_NEXT: c->wz = value_inc(c->wz,1); return c->wz;
    case ADDR_PORT: c->wz = value_join(c->temp,c->temp); return c->wz;
    }
    return unknown_value();
}
static value output(const struct cpu *c, enum data_source source)
{
    switch (source) {
    case DATA_A: return c->r[7];
    case DATA_REG: return c->r[c->decoded.src];
    case DATA_L: return c->r[5];
    case DATA_H: return c->r[4];
    case DATA_PUSH_HIGH: return value_high(c->saved_pair);
    case DATA_PUSH_LOW: return value_low(c->saved_pair);
    case DATA_PC_HIGH: return value_high(c->pc);
    case DATA_PC_LOW: return value_low(c->pc);
    default: return c->temp;
    }
}
static uint8_t status(enum machine_cycle kind, int halted)
{
    switch (kind) {
    case MACHINE_FETCH: return 0xa2;
    case MACHINE_MEMORY_READ: return 0x82;
    case MACHINE_MEMORY_WRITE: return 0x00;
    case MACHINE_STACK_READ: return 0x86;
    case MACHINE_STACK_WRITE: return 0x04;
    case MACHINE_INPUT: return 0x42;
    case MACHINE_OUTPUT: return 0x10;
    case MACHINE_INTERRUPT: return halted ? 0x2b : 0x23;
    case MACHINE_HALT: return 0x8a;
    default: return 0;
    }
}
static enum machine_error receive(struct cpu *c, const struct cpu_cycle *q, value data)
{
    struct opcode d = c->decoded;
    c->internal_bus = data; c->temp = data;
    switch (q->transfer) {
    case TRANSFER_FETCH:
        if (!value_known(data,8)) return MACHINE_INDETERMINATE;
        c->instruction = data; c->opcode = (uint8_t)data.bits; c->opcode_known = 1;
        c->decoded = opcode_decode(c->opcode); c->cycles[0].states = c->decoded.fetch_states; break;
    case TRANSFER_WZ_LOW: case TRANSFER_RETURN_LOW: c->wz = value_join(value_high(c->wz),data); break;
    case TRANSFER_WZ_HIGH: case TRANSFER_RETURN_HIGH: c->wz = value_join(data,value_low(c->wz)); break;
    case TRANSFER_REG:
        if (d.operation == OP_LHLD) c->r[c->index == 3 ? 5 : 4] = data;
        else c->r[d.dst] = data;
        break;
    case TRANSFER_PAIR_LOW: set_pair(c,d.pair,value_join(value_high(pair(c,d.pair)),data)); break;
    case TRANSFER_PAIR_HIGH: set_pair(c,d.pair,value_join(data,value_low(pair(c,d.pair)))); break;
    case TRANSFER_POP_LOW:
        if (d.pair == 3) { c->flags = data; c->flags.bits = (data.bits & 0xd5) | 2; c->flags.known = (data.known & 0xd5) | 0x2a; }
        else set_pair(c,d.pair,value_join(value_high(pair(c,d.pair)),data));
        break;
    case TRANSFER_POP_HIGH:
        if (d.pair == 3) c->r[7] = data;
        else set_pair(c,d.pair,value_join(data,value_low(pair(c,d.pair))));
        break;
    case TRANSFER_ALU: arithmetic(c,d.alu,data,1); break;
    case TRANSFER_MODIFY: modify(c,data); break;
    case TRANSFER_INPUT: c->r[7] = data; break;
    default: break;
    }
    return MACHINE_OK;
}
static void finish(struct cpu *c, const struct machine_inputs *in)
{
    enum operation op = c->decoded.operation;
    if ((op == OP_JMP || op == OP_CALL || op == OP_RST || op == OP_RET ||
        op == OP_JCOND || op == OP_CCOND || op == OP_RCOND) && c->taken) {
        c->target = c->wz; c->target_valid = 1;
    }
    if (op == OP_XTHL) set_pair(c,2,c->wz);
    ++c->instructions; c->instruction_done = 1;
    if (c->ei_delay) --c->ei_delay;
    c->interrupt_cycle = c->inte && !c->ei_delay && in->interrupt && !in->hold;
    if (op == OP_HALT) {
        c->halted = !c->interrupt_cycle;
        if (c->halted) { c->address_drive = 0; c->data_drive = 0; }
    }
    if (!c->halted) begin_fetch(c);
}
enum machine_error cpu_edge(struct cpu *c, enum machine_edge edge,
                            const struct machine_inputs *in, value bus)
{
    struct cpu_cycle *q;
    enum machine_error err;
    c->instruction_done = 0; c->reset_event = 0;
    if (edge == MACHINE_PHI1_RISE) c->reset_latch = in->reset;
    if (edge == MACHINE_PHI2_RISE) {
        if (c->reset_latch) {
            if (c->reset_count < 3) ++c->reset_count;
            if (c->reset_count >= 3) {
                c->reset_event = !c->reset_active; c->reset_active = 1;
                apply_reset(c);
            }
            return MACHINE_OK;
        }
        c->reset_count = 0;
        if (c->reset_active) { c->reset_active = 0; c->started = 2; return MACHINE_OK; }
    }
    if (c->reset_latch || c->reset_active || !c->started) return MACHINE_OK;
    if (c->started == 2) {
        if (edge != MACHINE_PHI1_RISE) return MACHINE_OK;
        c->started = 1;
    }
    if (c->hold_freeze) {
        if (edge == MACHINE_PHI1_RISE && !in->hold) { c->hlda = 0; c->hold_latch = 0; c->hold_freeze = 0; }
        else return MACHINE_OK;
    }
    if (c->halted) {
        if (edge == MACHINE_PHI2_RISE && in->hold) { c->hold_latch = 1; }
        if (edge == MACHINE_PHI1_RISE && c->hold_latch) { c->hlda = 1; }
        if (edge == MACHINE_PHI2_RISE && c->hlda) { c->address_drive = 0; c->data_drive = 0; c->hold_freeze = 1; }
        if (edge == MACHINE_PHI1_RISE && c->interrupt_latch && !in->hold) {
            c->interrupt_cycle = 1; c->halted = 0; c->wait = 0; begin_fetch(c);
        } else {
            if (edge == MACHINE_PHI2_RISE) c->interrupt_latch = in->interrupt && c->inte && !c->ei_delay;
            return MACHINE_OK;
        }
    }
    q = &c->cycles[c->index];
    if (edge == MACHINE_PHI1_RISE) {
        c->wait = c->t == 0;
        if (c->write_pending) { c->wr_n = 1; c->write_pending = 0; }
        if (c->hold_latch && (c->t == 3 ? cpu_is_read(q->kind) : c->t == 1 || c->t == 4)) c->hlda = 1;
        if (cpu_is_write(q->kind) && (c->t == 0 || c->t == 3)) { c->wr_n = 0; c->write_pending = 1; }
    }
    if (edge == MACHINE_PHI2_RISE) {
        if (c->t == 1) {
            c->alu_active = 0;
            c->address = address(c,q);
            if (q->kind != MACHINE_INTERNAL && !value_known(c->address,16)) return MACHINE_INDETERMINATE;
            c->status = status(q->kind,c->halted);
            if (q->kind == MACHINE_INTERRUPT && c->index != 0) c->status &= (uint8_t)~0x20u;
            c->sync = q->kind != MACHINE_INTERNAL;
            c->output = value_low(known_value(c->status)); c->data_drive = c->sync;
            c->address_drive = q->kind != MACHINE_INTERNAL;
            if (q->kind == MACHINE_INTERRUPT) c->inte = 0;
            if (q->kind == MACHINE_INTERNAL && c->decoded.operation == OP_DAD) {
                unsigned hi = c->index == 2;
                value right = hi ? value_high(pair(c,c->decoded.pair)) : value_low(pair(c,c->decoded.pair));
                c->internal_bus = right; c->temp = right; c->alu_right = right;
            }
        } else if (c->t == 2) {
            c->sync = 0;
            if (c->index == 0 && c->pending_alu) {
                c->r[7] = c->pending_a; c->flags = c->pending_flags; c->pending_alu = 0;
            }
            if (q->address == ADDR_PC && q->kind != MACHINE_INTERRUPT && q->kind != MACHINE_HALT) {
                c->pc = value_inc(c->address,1); c->target_valid = 0;
            }
            if (q->kind == MACHINE_INTERRUPT && c->index == 0) {
                c->pc = c->address; c->target_valid = 0;
            }
            if (q->address == ADDR_PUSH && c->index + 1 < c->cycle_count) c->sp = value_inc(c->sp,-1);
            if (q->kind == MACHINE_STACK_READ && c->decoded.operation != OP_XTHL) c->sp = value_inc(c->sp,1);
            c->dbin = cpu_is_read(q->kind);
            c->data_drive = cpu_is_write(q->kind);
            if (c->data_drive) c->output = output(c,q->data);
            if (q->kind == MACHINE_INTERNAL && c->decoded.operation == OP_DAD) {
                unsigned hi = c->index == 2;
                c->alu_left = c->r[hi ? 4 : 5]; c->internal_bus = c->alu_left;
            }
        } else if (c->t == 3) {
            if (cpu_is_read(q->kind)) { err = receive(c,q,value_low(bus)); if (err) return err; }
            c->dbin = 0;
            if (q->kind == MACHINE_HALT) { c->address_drive = 0; c->data_drive = 0; }
            if (q->kind == MACHINE_INTERNAL && c->decoded.operation == OP_DAD) {
                unsigned hi = c->index == 2;
                value left = c->r[hi ? 4 : 5], right = hi ? value_high(pair(c,c->decoded.pair)) : value_low(pair(c,c->decoded.pair));
                struct alu_result r = alu_run(hi ? ALU_ADC : ALU_ADD,left,right,c->flags);
                c->alu_left = left; c->alu_right = right; c->alu_result = r.result;
                c->alu_active = 1; c->alu_operation = hi ? ALU_ADC : ALU_ADD;
                c->r[hi ? 4 : 5] = r.result; c->internal_bus = r.result;
                c->flags.bits = (c->flags.bits & ~FLAG_C) | (r.flags.bits & FLAG_C);
                c->flags.known = (c->flags.known & ~FLAG_C) | (r.flags.known & FLAG_C);
            }
        } else if (c->t == 4 && c->index == 0) {
            err = plan(c); if (err) return err;
        } else if (c->t == 5 && c->index == 0) {
            switch (c->decoded.operation) {
            case OP_MOV: c->r[c->decoded.dst] = c->temp; break;
            case OP_INR: case OP_DCR: c->r[c->decoded.dst] = c->temp; break;
            case OP_INX: set_pair(c,c->decoded.pair,value_inc(pair(c,c->decoded.pair),1)); break;
            case OP_DCX: set_pair(c,c->decoded.pair,value_inc(pair(c,c->decoded.pair),-1)); break;
            case OP_PUSH: case OP_RST: c->sp = value_inc(c->sp,-1); break;
            case OP_CALL: case OP_CCOND: if (c->taken) c->sp = value_inc(c->sp,-1); break;
            case OP_SPHL: c->sp = pair(c,2); break;
            case OP_PCHL: c->target = pair(c,2); c->target_valid = 1; break;
            default: break;
            }
        }
        if (c->hlda) { c->address_drive = 0; c->data_drive = 0; }
    }
    if (edge == MACHINE_PHI2_FALL) {
        if ((c->t == 2 || c->t == 0) && (q->kind == MACHINE_INTERNAL || in->ready)) c->hold_latch = in->hold;
        if (c->t == 2 || c->t == 0) {
            c->t = q->kind == MACHINE_INTERNAL || in->ready ? 3 : 0;
        } else if (c->t >= q->states) {
            if (c->index + 1 < c->cycle_count) { ++c->index; c->t = 1; }
            else finish(c,in);
            if (c->hlda) c->hold_freeze = 1;
        } else ++c->t;
    }
    return MACHINE_OK;
}
