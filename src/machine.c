#include <stdlib.h>
#include <string.h>
#include "machine.h"
#include "cpu.h"
#include "memory.h"
#include "io.h"
#include "bus.h"
#include "clock.h"

struct machine {
    struct cpu cpu;
    struct memory memory;
    struct io io;
    struct clock_state clock;
    struct machine_inputs inputs;
    struct machine_bus address_bus, data_bus;
    struct machine_event events[MACHINE_MAX_EVENTS];
    unsigned event_count;
    uint8_t locked;
    value pending_write_address, pending_write_data;
    enum machine_cycle pending_write_cycle;
};
static enum machine_error target(const machine *m, enum machine_cycle cycle, value address, unsigned *device)
{
    unsigned a;
    *device = 0;
    if (!value_known(address,16)) return MACHINE_INDETERMINATE;
    a = address.bits;
    if (cycle == MACHINE_INTERRUPT) return MACHINE_OK;
    if (cycle == MACHINE_INPUT || cycle == MACHINE_OUTPUT) {
        *device = m->io.devices[a & 255];
        return *device ? MACHINE_OK : MACHINE_UNMAPPED;
    }
    if (!m->memory.kind[a]) return MACHINE_UNMAPPED;
    *device = m->memory.device[a];
    if (cpu_is_write(cycle) && m->memory.kind[a] == MACHINE_ROM + 1) return MACHINE_READ_ONLY;
    return MACHINE_OK;
}
static enum machine_error resolve(const machine *m, const struct cpu *c,
                                 struct machine_bus *address_bus, struct machine_bus *data_bus)
{
    unsigned i, device;
    enum machine_error err;
    enum machine_cycle kind = c->cycles[c->index].kind;
    bus_clear(address_bus); bus_clear(data_bus);
    if (c->address_drive) bus_drive(address_bus,c->address,65535,1u);
    if (c->data_drive) bus_drive(data_bus,c->output,255,1u);
    if (c->dbin && c->address_drive) {
        err = target(m,kind,c->address,&device); if (err) return err;
        if (!device && kind != MACHINE_INTERRUPT) bus_drive(data_bus,m->memory.bytes[c->address.bits],255,2u);
    }
    for (i = 0; i < MACHINE_MAX_DRIVERS; ++i) {
        const struct machine_driver *d = &m->inputs.devices[i];
        bus_drive(data_bus,d->value,d->drive_mask,1u << (i + 2));
    }
    return MACHINE_OK;
}
enum machine_error machine_create(machine **out)
{
    machine *m;
    if (!out) return MACHINE_INVALID;
    *out = NULL;
    m = calloc(1,sizeof(*m));
    if (!m) return MACHINE_NOMEM;
    cpu_init(&m->cpu); m->inputs.ready = 1;
    *out = m; return MACHINE_OK;
}
void machine_destroy(machine *m) { free(m); }
enum machine_error machine_map_memory(machine *m, const struct machine_memory_region *r)
{
    if (!m) return MACHINE_INVALID;
    if (m->locked) return MACHINE_LOCKED;
    return memory_map(&m->memory,r);
}
enum machine_error machine_map_io(machine *m, const struct machine_io_region *r)
{
    if (!m) return MACHINE_INVALID;
    if (m->locked) return MACHINE_LOCKED;
    return io_map(&m->io,r);
}
enum machine_error machine_load_rom(machine *m, uint16_t address, const uint8_t *bytes, size_t length)
{
    if (!m) return MACHINE_INVALID;
    if (m->locked) return MACHINE_LOCKED;
    return memory_load(&m->memory,address,bytes,length);
}
enum machine_error machine_set_inputs(machine *m, const struct machine_inputs *in)
{
    unsigned i;
    if (!m || !in || in->reset > 1 || in->ready > 1 || in->hold > 1 || in->interrupt > 1) return MACHINE_INVALID;
    for (i = 0; i < MACHINE_MAX_DRIVERS; ++i)
        if ((in->devices[i].value.bits | in->devices[i].value.known) > 255) return MACHINE_INVALID;
    m->inputs = *in;
    for (i = 0; i < MACHINE_MAX_DRIVERS; ++i) m->inputs.devices[i].value = value_low(m->inputs.devices[i].value);
    return MACHINE_OK;
}
static void event(struct machine_event *events, unsigned *count, enum machine_event_kind kind,
                  enum machine_cycle cycle, value address, value data, unsigned device)
{
    struct machine_event *e = &events[(*count)++];
    e->kind = kind; e->cycle = cycle; e->address = address; e->data = data; e->device = device;
}
enum machine_error machine_step(machine *m)
{
    struct cpu next;
    struct clock_state clock;
    struct machine_bus address_bus, data_bus;
    struct machine_event events[MACHINE_MAX_EVENTS] = {{0}};
    enum machine_error err;
    enum machine_edge edge;
    enum machine_cycle kind;
    unsigned count = 0, device = 0, write_native = 0;
    value write_address = unknown_value(), write_data = unknown_value();
    value pending_address, pending_data;
    enum machine_cycle pending_cycle;
    int transferring;
    if (!m) return MACHINE_INVALID;
    next = m->cpu; clock = m->clock; edge = clock.next;
    kind = next.cycles[next.index].kind;
    pending_address = m->pending_write_address; pending_data = m->pending_write_data;
    pending_cycle = m->pending_write_cycle;
    err = resolve(m,&next,&address_bus,&data_bus); if (err) return err;
    transferring = next.started == 1 && !next.reset_latch && !next.reset_active && !next.hold_freeze && !next.halted;
    if (transferring && edge == MACHINE_PHI1_RISE) {
        if (next.write_pending && !(cpu_is_write(kind) && (next.t == 0 || next.t == 3))) {
            err = target(m,pending_cycle,pending_address,&device); if (err) return err;
            write_address = pending_address; write_data = pending_data;
            write_native = device == 0;
            event(events,&count,MACHINE_EVENT_WRITE,pending_cycle,write_address,write_data,device);
        }
        if (cpu_is_write(kind) && (next.t == 0 || next.t == 3)) {
            err = target(m,kind,next.address,&device); if (err) return err;
            pending_address = next.address; pending_data = value_low(data_bus.value); pending_cycle = kind;
        }
    }
    if (transferring && edge == MACHINE_PHI2_RISE && next.t == 3) {
        if (cpu_is_read(kind)) {
            err = target(m,kind,next.address,&device); if (err) return err;
            event(events,&count,MACHINE_EVENT_READ,kind,next.address,data_bus.value,device);
        }
        if (cpu_is_write(kind)) {
            err = target(m,kind,next.address,&device); if (err) return err;
            pending_address = next.address; pending_data = value_low(data_bus.value); pending_cycle = kind;
        }
    }
    err = cpu_edge(&next,edge,&m->inputs,data_bus.value); if (err) return err;
    err = clock_step(&clock); if (err) return err;
    err = resolve(m,&next,&address_bus,&data_bus); if (err) return err;
    if (next.instruction_done) event(events,&count,MACHINE_EVENT_INSTRUCTION,kind,next.pc,next.instruction,0);
    if (next.reset_event) event(events,&count,MACHINE_EVENT_RESET,kind,next.pc,known_value(0),0);
    /* Only the following block commits the edge. No host callbacks occur. */
    if (write_native) m->memory.bytes[write_address.bits] = write_data;
    m->cpu = next; m->clock = clock; m->address_bus = address_bus; m->data_bus = data_bus;
    m->event_count = count; memcpy(m->events,events,sizeof(events)); m->locked = 1;
    m->pending_write_address = pending_address; m->pending_write_data = pending_data;
    m->pending_write_cycle = pending_cycle;
    return MACHINE_OK;
}
enum machine_error machine_observe(const machine *m, struct machine_snapshot *out)
{
    const struct cpu *c;
    if (!m || !out) return MACHINE_INVALID;
    memset(out,0,sizeof(*out)); c = &m->cpu;
    out->edges=m->clock.edges; out->tstates=m->clock.tstates; out->time_ns=m->clock.time_ns;
    out->next_edge=m->clock.next; out->phi1=m->clock.phi1; out->phi2=m->clock.phi2;
    out->instructions=c->instructions; out->tstate=c->t; out->cycle_index=c->index;
    out->cycle=c->cycles[c->index].kind;
    out->a=c->r[7]; out->b=c->r[0]; out->c=c->r[1]; out->d=c->r[2]; out->e=c->r[3]; out->h=c->r[4]; out->l=c->r[5];
    out->flags=c->flags; out->pc=c->pc; out->sp=c->sp; out->instruction=c->instruction;
    out->temporary=c->temp; out->wz=c->wz; out->internal_bus=c->internal_bus;
    out->alu_left=c->alu_left; out->alu_right=c->alu_right; out->alu_result=c->alu_result;
    out->alu_operation=c->alu_operation; out->alu_active=c->alu_active;
    out->opcode=c->opcode; out->opcode_known=c->opcode_known;
    out->sync=c->sync; out->dbin=c->dbin; out->wr_n=c->wr_n; out->wait=c->wait;
    out->hlda=c->hlda; out->inte=c->inte; out->halted=c->halted; out->reset_active=c->reset_active;
    out->status=c->status; out->address_bus=m->address_bus; out->data_bus=m->data_bus;
    out->event_count=m->event_count; memcpy(out->events,m->events,sizeof(out->events));
    return MACHINE_OK;
}
enum machine_error machine_peek(const machine *m, uint16_t address, machine_value *out)
{
    if (!m || !out) return MACHINE_INVALID;
    if (!m->memory.kind[address]) return MACHINE_UNMAPPED;
    if (m->memory.kind[address] == MACHINE_EXTERNAL + 1) return MACHINE_INVALID;
    *out=m->memory.bytes[address]; return MACHINE_OK;
}
const char *machine_error_string(enum machine_error e)
{
    switch (e) {
    case MACHINE_OK: return "success";
    case MACHINE_INVALID: return "invalid argument";
    case MACHINE_NOMEM: return "allocation failed";
    case MACHINE_OVERLAP: return "mapping overlap";
    case MACHINE_LOCKED: return "configuration locked";
    case MACHINE_UNMAPPED: return "unmapped address or port";
    case MACHINE_READ_ONLY: return "write to non-writable memory";
    case MACHINE_INDETERMINATE: return "unknown control, address or opcode";
    case MACHINE_OVERFLOW: return "simulation counter overflow";
    }
    return "invalid error code";
}
