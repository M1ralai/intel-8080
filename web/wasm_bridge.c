/* Freestanding WebAssembly bridge for lib8080.
 * Zero host imports: provides standalone allocator/memops and a 1024-edge
 * delta undo buffer for true hardware clock-edge rewind (time-travel). */
#include <stddef.h>
#include <stdint.h>

#define WASM_EXPORT(name) __attribute__((export_name(#name), visibility("default")))

void *memset(void *dst, int c, size_t n)
{
    unsigned char *p = (unsigned char *)dst;
    while (n--) *p++ = (unsigned char)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}

/* Single static machine slot for freestanding calloc/free */
static uint8_t heap_arena[524288];
static size_t heap_offset = 0;

void *calloc(size_t count, size_t size)
{
    size_t total = count * size;
    void *ptr;
    total = (total + 7u) & ~7u;
    if (heap_offset + total > sizeof(heap_arena)) return NULL;
    ptr = &heap_arena[heap_offset];
    heap_offset += total;
    memset(ptr, 0, total);
    return ptr;
}

void free(void *ptr)
{
    (void)ptr;
}

#include "logic.c"
#include "bus.c"
#include "alu.c"
#include "memory.c"
#include "io.c"
#include "clock.c"
#include "opcode.c"
#include "cpu.c"
#include "machine.c"

#define HISTORY_CAPACITY 1024u

struct undo_frame {
    struct cpu cpu;
    struct clock_state clock;
    struct machine_bus address_bus, data_bus;
    struct machine_event events[MACHINE_MAX_EVENTS];
    unsigned event_count;
    value pending_write_address, pending_write_data;
    enum machine_cycle pending_write_cycle;
    uint8_t had_ram_write;
    uint16_t ram_write_addr;
    value old_ram_value;
};

static machine *g_machine = NULL;
static struct machine_inputs g_inputs;
static struct machine_snapshot g_snap;
static enum machine_error g_last_error = MACHINE_OK;
static struct undo_frame g_history[HISTORY_CAPACITY];
static unsigned g_history_head = 0;
static unsigned g_history_count = 0;

static uint8_t g_rom_staging[65536];
static char g_console_buf[16384];
static unsigned g_console_len = 0;

static void console_clear(void)
{
    g_console_len = 0;
    g_console_buf[0] = '\0';
}

static void console_putc(char c)
{
    if (c == '\r') return;
    if (g_console_len + 1 < sizeof(g_console_buf)) {
        g_console_buf[g_console_len++] = c;
        g_console_buf[g_console_len] = '\0';
    }
}

static void refresh_snapshot(void)
{
    if (g_machine) machine_observe(g_machine, &g_snap);
}

WASM_EXPORT(wasm_get_rom_staging_ptr)
uint8_t *wasm_get_rom_staging_ptr(void)
{
    return g_rom_staging;
}

WASM_EXPORT(wasm_get_console_ptr)
const char *wasm_get_console_ptr(void)
{
    return g_console_buf;
}

WASM_EXPORT(wasm_get_console_len)
unsigned wasm_get_console_len(void)
{
    return g_console_len;
}

WASM_EXPORT(wasm_clear_console)
void wasm_clear_console(void)
{
    console_clear();
}

/* Boot a standalone ROM at 0x0000..0x0FFF and RAM at 0x1000..0xFFFF, plus 256 I/O ports on device 1. */
WASM_EXPORT(wasm_init_program)
int wasm_init_program(unsigned length, int auto_reset)
{
    struct machine_memory_region rom_reg = { 0x0000, 0x1000, MACHINE_ROM, 0 };
    struct machine_memory_region ram_reg = { 0x1000, 0xF000, MACHINE_RAM, 0 };
    struct machine_io_region io_reg = { 0, 256, 1 };
    unsigned i;

    if (length == 0 || length > 0x1000) return MACHINE_INVALID;
    heap_offset = 0;
    g_machine = NULL;
    g_history_head = 0;
    g_history_count = 0;
    console_clear();

    g_last_error = machine_create(&g_machine);
    if (g_last_error) return g_last_error;
    g_last_error = machine_map_memory(g_machine, &rom_reg);
    if (g_last_error) return g_last_error;
    g_last_error = machine_load_rom(g_machine, 0x0000, g_rom_staging, length);
    if (g_last_error) return g_last_error;
    g_last_error = machine_map_memory(g_machine, &ram_reg);
    if (g_last_error) return g_last_error;
    g_last_error = machine_map_io(g_machine, &io_reg);
    if (g_last_error) return g_last_error;

    memset(&g_inputs, 0, sizeof(g_inputs));
    g_inputs.ready = 1;
    g_inputs.reset = 1;
    machine_set_inputs(g_machine, &g_inputs);

    if (auto_reset) {
        for (i = 0; i < 16; ++i) machine_step(g_machine);
        g_inputs.reset = 0;
        machine_set_inputs(g_machine, &g_inputs);
    }
    refresh_snapshot();
    return MACHINE_OK;
}

/* Boot a CP/M .COM binary loaded into g_rom_staging[0..length-1] using the real 8080 boot copy routine. */
WASM_EXPORT(wasm_init_cpm)
int wasm_init_cpm(unsigned length, int fast_forward_boot)
{
    uint8_t boot[256] = { 0 };
    const uint8_t copy[] = {
        0x31, 0x00, 0x90, 0x21, 0x00, 0xa0, 0x11, 0x00, 0x01, 0x01, 0x00, 0x00,
        0x7e, 0x12, 0x23, 0x13, 0x0b, 0x78, 0xb1, 0xc2, 0x2c, 0x00,
        0x21, 0xd3, 0xfe, 0x22, 0x00, 0x9f, 0x3e, 0xc9, 0x32, 0x02, 0x9f, 0xc3, 0x00, 0x01
    };
    struct machine_memory_region zpage = { 0x0000, 0x0100, MACHINE_ROM, 0 };
    struct machine_memory_region tpa   = { 0x0100, 0x9F00, MACHINE_RAM, 0 };
    struct machine_memory_region hirom = { 0xA000, 0x6000, MACHINE_ROM, 0 };
    struct machine_io_region io_reg    = { 0, 256, 1 };
    unsigned i;

    if (length == 0 || length > 0x6000) return MACHINE_INVALID;
    heap_offset = 0;
    g_machine = NULL;
    g_history_head = 0;
    g_history_count = 0;
    console_clear();

    boot[0] = 0xc3; boot[1] = 0x20; boot[2] = 0x00;
    boot[5] = 0xc3; boot[6] = 0x00; boot[7] = 0x9f;
    memcpy(boot + 0x20, copy, sizeof(copy));
    boot[0x2a] = (uint8_t)(length & 0xFF);
    boot[0x2b] = (uint8_t)((length >> 8) & 0xFF);

    g_last_error = machine_create(&g_machine);
    if (g_last_error) return g_last_error;
    if ((g_last_error = machine_map_memory(g_machine, &zpage))) return g_last_error;
    if ((g_last_error = machine_load_rom(g_machine, 0x0000, boot, sizeof(boot)))) return g_last_error;
    if ((g_last_error = machine_map_memory(g_machine, &tpa))) return g_last_error;
    if ((g_last_error = machine_map_memory(g_machine, &hirom))) return g_last_error;
    if ((g_last_error = machine_load_rom(g_machine, 0xA000, g_rom_staging, length))) return g_last_error;
    if ((g_last_error = machine_map_io(g_machine, &io_reg))) return g_last_error;

    memset(&g_inputs, 0, sizeof(g_inputs));
    g_inputs.ready = 1;
    g_inputs.reset = 1;
    machine_set_inputs(g_machine, &g_inputs);
    for (i = 0; i < 16; ++i) machine_step(g_machine);
    g_inputs.reset = 0;
    machine_set_inputs(g_machine, &g_inputs);

    if (fast_forward_boot) {
        /* Step until the bootloader jumps to 0x0100 (M1 FETCH at 0x0100) */
        for (i = 0; i < 5000000u; ++i) {
            if ((g_last_error = machine_step(g_machine))) break;
            if (g_machine->cpu.cycles[g_machine->cpu.index].kind == MACHINE_FETCH &&
                g_machine->cpu.sync && g_machine->address_bus.value.bits == 0x0100) {
                break;
            }
        }
    }
    refresh_snapshot();
    return g_last_error;
}

WASM_EXPORT(wasm_set_pins)
int wasm_set_pins(unsigned reset, unsigned ready, unsigned hold, unsigned interrupt)
{
    if (!g_machine) return MACHINE_INVALID;
    g_inputs.reset = (uint8_t)(reset ? 1 : 0);
    g_inputs.ready = (uint8_t)(ready ? 1 : 0);
    g_inputs.hold = (uint8_t)(hold ? 1 : 0);
    g_inputs.interrupt = (uint8_t)(interrupt ? 1 : 0);
    g_last_error = machine_set_inputs(g_machine, &g_inputs);
    return g_last_error;
}

WASM_EXPORT(wasm_set_device_driver)
int wasm_set_device_driver(unsigned index, unsigned bits, unsigned known, unsigned drive_mask)
{
    if (!g_machine || index >= MACHINE_MAX_DRIVERS) return MACHINE_INVALID;
    g_inputs.devices[index].value.bits = (uint16_t)(bits & 0xFF);
    g_inputs.devices[index].value.known = (uint16_t)(known & 0xFF);
    g_inputs.devices[index].drive_mask = (uint8_t)(drive_mask & 0xFF);
    g_last_error = machine_set_inputs(g_machine, &g_inputs);
    return g_last_error;
}

/* Advance one clock edge and record undo frame + CP/M BDOS console output if port 0xFE was written. */
WASM_EXPORT(wasm_step_edge)
int wasm_step_edge(void)
{
    struct undo_frame *uf;
    unsigned slot, j;
    int check_ram_write;
    uint16_t pend_addr;
    value old_val = { 0, 0 };

    if (!g_machine) return MACHINE_INVALID;

    check_ram_write = (g_machine->clock.next == MACHINE_PHI1_RISE && g_machine->cpu.write_pending);
    pend_addr = g_machine->pending_write_address.bits;
    if (check_ram_write) old_val = g_machine->memory.bytes[pend_addr];

    slot = (g_history_head + g_history_count) % HISTORY_CAPACITY;
    if (g_history_count == HISTORY_CAPACITY) {
        g_history_head = (g_history_head + 1) % HISTORY_CAPACITY;
    } else {
        ++g_history_count;
    }
    uf = &g_history[slot];
    uf->cpu = g_machine->cpu;
    uf->clock = g_machine->clock;
    uf->address_bus = g_machine->address_bus;
    uf->data_bus = g_machine->data_bus;
    memcpy(uf->events, g_machine->events, sizeof(g_machine->events));
    uf->event_count = g_machine->event_count;
    uf->pending_write_address = g_machine->pending_write_address;
    uf->pending_write_data = g_machine->pending_write_data;
    uf->pending_write_cycle = g_machine->pending_write_cycle;
    uf->had_ram_write = 0;
    uf->ram_write_addr = pend_addr;
    uf->old_ram_value = old_val;

    g_last_error = machine_step(g_machine);
    if (g_last_error != MACHINE_OK) {
        /* Failed edge is atomic; pop the undo frame */
        if (g_history_count > 0) --g_history_count;
        refresh_snapshot();
        return g_last_error;
    }

    for (j = 0; j < g_machine->event_count; ++j) {
        const struct machine_event *ev = &g_machine->events[j];
        if (ev->kind == MACHINE_EVENT_WRITE && ev->device == 0) {
            uf->had_ram_write = 1;
        }
        if (ev->kind == MACHINE_EVENT_WRITE && ev->cycle == MACHINE_OUTPUT &&
            (ev->address.bits & 0xFF) == 0xFE) {
            unsigned c_reg = g_machine->cpu.r[1].bits & 0xFF;
            if (c_reg == 2) {
                console_putc((char)(g_machine->cpu.r[3].bits & 0xFF));
            } else if (c_reg == 9) {
                unsigned addr = ((g_machine->cpu.r[2].bits & 0xFF) << 8) | (g_machine->cpu.r[3].bits & 0xFF);
                unsigned k;
                for (k = 0; k < 4096; ++k) {
                    machine_value v;
                    if (machine_peek(g_machine, (uint16_t)(addr + k), &v) != MACHINE_OK) break;
                    if ((v.bits & 0xFF) == '$') break;
                    console_putc((char)(v.bits & 0xFF));
                }
            }
        }
    }

    refresh_snapshot();
    return MACHINE_OK;
}

/* Rewind exactly 1 clock edge from the undo history buffer. */
WASM_EXPORT(wasm_step_back)
int wasm_step_back(void)
{
    unsigned slot;
    const struct undo_frame *uf;
    if (!g_machine || g_history_count == 0) return MACHINE_INVALID;
    --g_history_count;
    slot = (g_history_head + g_history_count) % HISTORY_CAPACITY;
    uf = &g_history[slot];

    if (uf->had_ram_write) {
        g_machine->memory.bytes[uf->ram_write_addr] = uf->old_ram_value;
    }
    g_machine->cpu = uf->cpu;
    g_machine->clock = uf->clock;
    g_machine->address_bus = uf->address_bus;
    g_machine->data_bus = uf->data_bus;
    memcpy(g_machine->events, uf->events, sizeof(g_machine->events));
    g_machine->event_count = uf->event_count;
    g_machine->pending_write_address = uf->pending_write_address;
    g_machine->pending_write_data = uf->pending_write_data;
    g_machine->pending_write_cycle = uf->pending_write_cycle;
    g_last_error = MACHINE_OK;
    refresh_snapshot();
    return MACHINE_OK;
}

WASM_EXPORT(wasm_get_history_count)
unsigned wasm_get_history_count(void)
{
    return g_history_count;
}

/* Step until the current T-state completes (up to 4 edges). */
WASM_EXPORT(wasm_step_tstate)
int wasm_step_tstate(void)
{
    unsigned i;
    for (i = 0; i < 4; ++i) {
        int err = wasm_step_edge();
        if (err != MACHINE_OK) return err;
        if (g_snap.next_edge == MACHINE_PHI1_RISE) break;
    }
    return MACHINE_OK;
}

/* Step until the next machine cycle begins (T1 PHI2_RISE where SYNC=1 or T1 of internal cycle). */
WASM_EXPORT(wasm_step_mcycle)
int wasm_step_mcycle(void)
{
    unsigned i;
    uint8_t start_idx = g_snap.cycle_index;
    uint64_t start_inst = g_snap.instructions;
    for (i = 0; i < 32; ++i) {
        int err = wasm_step_edge();
        if (err != MACHINE_OK) return err;
        if (g_snap.halted) break;
        if ((g_snap.cycle_index != start_idx || g_snap.instructions != start_inst) &&
            g_snap.tstate == 1 && g_snap.next_edge == MACHINE_PHI2_FALL) {
            break;
        }
    }
    return MACHINE_OK;
}

/* Step until an instruction finishes (up to 80 edges). */
WASM_EXPORT(wasm_step_instruction)
int wasm_step_instruction(void)
{
    unsigned i;
    uint64_t start_inst = g_snap.instructions;
    for (i = 0; i < 80; ++i) {
        int err = wasm_step_edge();
        if (err != MACHINE_OK) return err;
        if (g_snap.halted || g_snap.instructions > start_inst) break;
    }
    return MACHINE_OK;
}

/* Run N clock edges in batch for high-speed execution without per-edge JS call overhead. */
WASM_EXPORT(wasm_run_edges)
int wasm_run_edges(unsigned count, int stop_on_halt, int stop_on_boot_zero)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        int err = wasm_step_edge();
        if (err != MACHINE_OK) return err;
        if (stop_on_halt && g_snap.halted) break;
        if (stop_on_boot_zero && g_snap.instructions > 20 &&
            g_snap.cycle == MACHINE_FETCH && g_snap.sync &&
            g_snap.address_bus.value.bits == 0x0000) {
            break;
        }
    }
    return MACHINE_OK;
}

/* Direct snapshot field getters for zero-marshaling JS access */
WASM_EXPORT(wasm_get_edges_low)      uint32_t wasm_get_edges_low(void)      { return (uint32_t)g_snap.edges; }
WASM_EXPORT(wasm_get_tstates_low)    uint32_t wasm_get_tstates_low(void)    { return (uint32_t)g_snap.tstates; }
WASM_EXPORT(wasm_get_time_ns_low)    uint32_t wasm_get_time_ns_low(void)    { return (uint32_t)g_snap.time_ns; }
WASM_EXPORT(wasm_get_inst_low)       uint32_t wasm_get_inst_low(void)       { return (uint32_t)g_snap.instructions; }
WASM_EXPORT(wasm_get_next_edge)      unsigned wasm_get_next_edge(void)      { return g_snap.next_edge; }
WASM_EXPORT(wasm_get_phi1)           unsigned wasm_get_phi1(void)           { return g_snap.phi1; }
WASM_EXPORT(wasm_get_phi2)           unsigned wasm_get_phi2(void)           { return g_snap.phi2; }
WASM_EXPORT(wasm_get_tstate)         unsigned wasm_get_tstate(void)         { return g_snap.tstate; }
WASM_EXPORT(wasm_get_cycle_index)    unsigned wasm_get_cycle_index(void)    { return g_snap.cycle_index; }
WASM_EXPORT(wasm_get_cycle_kind)     unsigned wasm_get_cycle_kind(void)     { return g_snap.cycle; }

/* Pack machine_value into (known << 16) | bits */
static uint32_t pack_val(machine_value v) { return ((uint32_t)v.known << 16) | (uint32_t)v.bits; }

WASM_EXPORT(wasm_get_reg_a)          uint32_t wasm_get_reg_a(void)          { return pack_val(g_snap.a); }
WASM_EXPORT(wasm_get_reg_b)          uint32_t wasm_get_reg_b(void)          { return pack_val(g_snap.b); }
WASM_EXPORT(wasm_get_reg_c)          uint32_t wasm_get_reg_c(void)          { return pack_val(g_snap.c); }
WASM_EXPORT(wasm_get_reg_d)          uint32_t wasm_get_reg_d(void)          { return pack_val(g_snap.d); }
WASM_EXPORT(wasm_get_reg_e)          uint32_t wasm_get_reg_e(void)          { return pack_val(g_snap.e); }
WASM_EXPORT(wasm_get_reg_h)          uint32_t wasm_get_reg_h(void)          { return pack_val(g_snap.h); }
WASM_EXPORT(wasm_get_reg_l)          uint32_t wasm_get_reg_l(void)          { return pack_val(g_snap.l); }
WASM_EXPORT(wasm_get_reg_flags)      uint32_t wasm_get_reg_flags(void)      { return pack_val(g_snap.flags); }
WASM_EXPORT(wasm_get_reg_pc)         uint32_t wasm_get_reg_pc(void)         { return pack_val(g_snap.pc); }
WASM_EXPORT(wasm_get_reg_sp)         uint32_t wasm_get_reg_sp(void)         { return pack_val(g_snap.sp); }
WASM_EXPORT(wasm_get_reg_ir)         uint32_t wasm_get_reg_ir(void)         { return pack_val(g_snap.instruction); }
WASM_EXPORT(wasm_get_reg_temp)       uint32_t wasm_get_reg_temp(void)       { return pack_val(g_snap.temporary); }
WASM_EXPORT(wasm_get_reg_wz)         uint32_t wasm_get_reg_wz(void)         { return pack_val(g_snap.wz); }
WASM_EXPORT(wasm_get_internal_bus)   uint32_t wasm_get_internal_bus(void)   { return pack_val(g_snap.internal_bus); }

WASM_EXPORT(wasm_get_alu_left)       uint32_t wasm_get_alu_left(void)       { return pack_val(g_snap.alu_left); }
WASM_EXPORT(wasm_get_alu_right)      uint32_t wasm_get_alu_right(void)      { return pack_val(g_snap.alu_right); }
WASM_EXPORT(wasm_get_alu_result)     uint32_t wasm_get_alu_result(void)     { return pack_val(g_snap.alu_result); }
WASM_EXPORT(wasm_get_alu_info)       uint32_t wasm_get_alu_info(void)       { return ((uint32_t)g_snap.alu_active << 8) | g_snap.alu_operation; }
WASM_EXPORT(wasm_get_opcode_info)    uint32_t wasm_get_opcode_info(void)    { return ((uint32_t)g_snap.opcode_known << 8) | g_snap.opcode; }

/* Control pins packed: bit0=sync, bit1=dbin, bit2=wr_n, bit3=wait, bit4=hlda, bit5=inte, bit6=halted, bit7=reset_active */
WASM_EXPORT(wasm_get_pins)
uint32_t wasm_get_pins(void)
{
    return (g_snap.sync ? 1u : 0u) |
           (g_snap.dbin ? 2u : 0u) |
           (g_snap.wr_n ? 4u : 0u) |
           (g_snap.wait ? 8u : 0u) |
           (g_snap.hlda ? 16u : 0u) |
           (g_snap.inte ? 32u : 0u) |
           (g_snap.halted ? 64u : 0u) |
           (g_snap.reset_active ? 128u : 0u) |
           ((uint32_t)g_snap.status << 8);
}

WASM_EXPORT(wasm_get_addr_bus_val)   uint32_t wasm_get_addr_bus_val(void)   { return pack_val(g_snap.address_bus.value); }
WASM_EXPORT(wasm_get_addr_bus_meta)  uint32_t wasm_get_addr_bus_meta(void)  { return ((uint32_t)g_snap.address_bus.conflict_mask << 16) | g_snap.address_bus.drive_mask; }
WASM_EXPORT(wasm_get_data_bus_val)   uint32_t wasm_get_data_bus_val(void)   { return pack_val(g_snap.data_bus.value); }
WASM_EXPORT(wasm_get_data_bus_meta)  uint32_t wasm_get_data_bus_meta(void)  { return ((uint32_t)g_snap.data_bus.conflict_mask << 16) | g_snap.data_bus.drive_mask; }
WASM_EXPORT(wasm_get_data_drivers)   uint32_t wasm_get_data_drivers(void)   { return g_snap.data_bus.drivers; }

WASM_EXPORT(wasm_get_last_error)     int wasm_get_last_error(void)          { return g_last_error; }
WASM_EXPORT(wasm_get_error_str)      const char *wasm_get_error_str(int e)  { return machine_error_string((enum machine_error)e); }

WASM_EXPORT(wasm_peek_memory)
uint32_t wasm_peek_memory(unsigned address)
{
    machine_value v = { 0, 0 };
    if (!g_machine) return 0;
    if (machine_peek(g_machine, (uint16_t)(address & 0xFFFF), &v) != MACHINE_OK) return 0xFFFFFFFFu;
    return pack_val(v);
}

WASM_EXPORT(wasm_get_event_count)
unsigned wasm_get_event_count(void)
{
    return g_snap.event_count;
}

WASM_EXPORT(wasm_get_event_meta)
uint32_t wasm_get_event_meta(unsigned idx)
{
    if (idx >= g_snap.event_count) return 0;
    return ((uint32_t)g_snap.events[idx].device << 16) |
           ((uint32_t)g_snap.events[idx].cycle << 8) |
           (uint32_t)g_snap.events[idx].kind;
}

WASM_EXPORT(wasm_get_event_addr)
uint32_t wasm_get_event_addr(unsigned idx)
{
    if (idx >= g_snap.event_count) return 0;
    return pack_val(g_snap.events[idx].address);
}

WASM_EXPORT(wasm_get_event_data)
uint32_t wasm_get_event_data(unsigned idx)
{
    if (idx >= g_snap.event_count) return 0;
    return pack_val(g_snap.events[idx].data);
}
