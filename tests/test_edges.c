#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "machine.h"

static machine *setup(const uint8_t *rom,size_t size,struct machine_inputs *in)
{
    machine *m;
    struct machine_memory_region r={0,0x1000,MACHINE_ROM,0};
    struct machine_io_region io={0,256,1};
    assert(machine_create(&m)==MACHINE_OK);
    assert(machine_map_memory(m,&r)==MACHINE_OK);
    assert(machine_load_rom(m,0,rom,size)==MACHINE_OK);
    r.address=0x1000;r.size=0xf000;r.kind=MACHINE_RAM;
    assert(machine_map_memory(m,&r)==MACHINE_OK);
    assert(machine_map_io(m,&io)==MACHINE_OK);
    memset(in,0,sizeof(*in));in->ready=1;in->reset=1;
    machine_set_inputs(m,in);
    for(unsigned i=0;i<16;++i) assert(machine_step(m)==MACHINE_OK);
    in->reset=0;machine_set_inputs(m,in);
    return m;
}
static void fetch_edges(void)
{
    const uint8_t rom[]={0x3e,0x29,0xc6,0x13,0x76};
    struct machine_inputs in;
    machine *m=setup(rom,sizeof(rom),&in);
    struct machine_snapshot s;
    unsigned sync=0,dbin=0,delayed=0,committed=0;
    for(unsigned i=0;i<1000;++i) {
        enum machine_edge edge;
        uint8_t t;
        machine_observe(m,&s);edge=s.next_edge;t=s.tstate;
        assert(machine_step(m)==MACHINE_OK);machine_observe(m,&s);
        assert(!(s.phi1 && s.phi2));
        if(i>=4 && s.instructions==0 && s.cycle_index==0) {
            if(edge==MACHINE_PHI2_RISE && t==1) { assert(s.sync && s.status==0xa2 && s.address_bus.value.bits==0);sync=1; }
            if(edge==MACHINE_PHI2_RISE && t==2) { assert(!s.sync && s.dbin && s.pc.bits==1);dbin=1; }
        }
        for(unsigned j=0;j<s.event_count;++j) if(s.events[j].kind==MACHINE_EVENT_INSTRUCTION && s.instructions==2) {
            assert(s.a.bits==0x29);delayed=1;
        }
        if(s.instructions==2 && edge==MACHINE_PHI2_RISE && t==2) {
            assert(s.a.bits==0x3c);committed=1;
        }
        if(s.halted) break;
    }
    assert(sync && dbin && delayed && committed);machine_destroy(m);
}
static void every_opcode(void)
{
    /* Set known registers/flags and memory entirely through executable code. */
    const uint8_t boot[]={0x31,0,0x80,0x21,0x40,0,0x22,0,0x80,
                         0x01,0,0x20,0x11,0,0x20,0x21,0,0x20,0x36,0x55,0xaf};
    const unsigned base_cycles[64]={
        4,10,7,5,5,5,7,4,4,10,7,5,5,5,7,4,
        4,10,7,5,5,5,7,4,4,10,7,5,5,5,7,4,
        4,10,16,5,5,5,7,4,4,10,16,5,5,5,7,4,
        4,10,13,5,10,10,10,4,4,10,13,5,5,5,7,4};
    const unsigned upper_cycles[64]={
        5,10,10,10,11,11,7,11,11,10,10,10,17,17,7,11,
        11,10,10,10,17,11,7,11,5,10,10,10,11,17,7,11,
        5,10,10,18,11,11,7,11,11,5,10,4,17,17,7,11,
        11,10,10,4,17,11,7,11,5,5,10,4,11,17,7,11};
    for(unsigned op=0;op<256;++op) {
        uint8_t rom[256]={0};
        struct machine_inputs in;
        struct machine_snapshot s;
        uint64_t begin=0,end=0;
        unsigned expected;
        machine *m;
        memcpy(rom,boot,sizeof(boot));rom[sizeof(boot)]=(uint8_t)op;
        rom[sizeof(boot)+1]=0x02;rom[sizeof(boot)+2]=0x20;
        m=setup(rom,sizeof(rom),&in);
        for(unsigned i=0;i<5000;++i) {
            enum machine_error e;
            machine_observe(m,&s);
            in.devices[0]=(struct machine_driver){{0x5a,255},(s.cycle==MACHINE_INPUT && s.dbin)?255:0};
            machine_set_inputs(m,&in);e=machine_step(m);machine_observe(m,&s);
            if(e) fprintf(stderr,"opcode %02x: %s at instruction %llu\n",op,machine_error_string(e),(unsigned long long)s.instructions);
            assert(e==MACHINE_OK);
            for(unsigned j=0;j<s.event_count;++j) if(s.events[j].kind==MACHINE_EVENT_INSTRUCTION) {
                if(s.instructions==8) begin=s.edges;
                if(s.instructions==9) end=s.edges;
            }
            if(end) break;
        }
        assert(begin && end);
        if(op<64) expected=base_cycles[op];
        else if(op<128) expected=op==0x76?7:(((op&7)==6 || ((op>>3)&7)==6)?7:5);
        else if(op<192) expected=(op&7)==6?7:4;
        else expected=upper_cycles[op-192];
        if(end-begin!=expected*4) fprintf(stderr,"opcode %02x: expected %u T got %llu\n",op,expected,(unsigned long long)((end-begin)/4));
        assert(end-begin==expected*4);machine_destroy(m);
    }
}
static void independent_reset(void)
{
    const uint8_t rom[]={0x3e,0x88,0x76};
    struct machine_inputs in;
    machine *a=setup(rom,sizeof(rom),&in),*b=setup(rom,sizeof(rom),&in),*short_rst=NULL;
    struct machine_memory_region r={0,0x1000,MACHINE_ROM,0};
    struct machine_snapshot before,after,s;
    /* A sub-3-T-state RESET pulse (e.g. 8 edges = 2 T-states) must not start the CPU. */
    assert(machine_create(&short_rst)==MACHINE_OK);
    assert(machine_map_memory(short_rst,&r)==MACHINE_OK);
    assert(machine_load_rom(short_rst,0,rom,sizeof(rom))==MACHINE_OK);
    memset(&in,0,sizeof(in));in.ready=1;in.reset=1;machine_set_inputs(short_rst,&in);
    for(unsigned i=0;i<8;++i) assert(machine_step(short_rst)==MACHINE_OK);
    in.reset=0;machine_set_inputs(short_rst,&in);
    for(unsigned i=0;i<20;++i) assert(machine_step(short_rst)==MACHINE_OK);
    machine_observe(short_rst,&s);
    assert(!s.sync && !s.dbin && s.instructions==0 && !s.address_bus.drive_mask);
    machine_destroy(short_rst);
    machine_observe(b,&before);
    for(unsigned i=0;i<200;++i) { assert(machine_step(a)==MACHINE_OK);machine_observe(a,&s);if(s.halted) break; }
    assert(s.a.bits==0x88 && s.halted && !s.address_bus.drive_mask && !s.data_bus.drive_mask);
    machine_observe(b,&after);assert(memcmp(&before,&after,sizeof(before))==0);
    in.reset=1;machine_set_inputs(a,&in);
    for(unsigned i=0;i<16;++i) assert(machine_step(a)==MACHINE_OK);
    machine_observe(a,&s);assert(s.a.bits==0x88 && s.a.known==255 && s.pc.bits==0 && s.pc.known==65535 && !s.inte);
    machine_destroy(a);machine_destroy(b);
}
static void dad_and_write_edges(void)
{
    /* LXI H,1234h; LXI D,5678h; DAD D; STA 0000h (ROM write fault at T3 PHI1_RISE) */
    const uint8_t rom[]={0x21,0x34,0x12,0x11,0x78,0x56,0x19,0x32,0x00,0x00,0x76};
    struct machine_inputs in;
    machine *m=setup(rom,sizeof(rom),&in);
    struct machine_snapshot s,before,after;
    unsigned dad_t1=0,dad_t2=0,dad_t3=0;
    enum machine_error e=MACHINE_OK;
    for(unsigned i=0;i<1000;++i) {
        enum machine_edge edge;
        uint8_t t;
        machine_observe(m,&before);edge=before.next_edge;t=before.tstate;
        e=machine_step(m);machine_observe(m,&s);
        if(e) break;
        if(s.opcode==0x19 && s.cycle==MACHINE_INTERNAL && s.cycle_index==1) {
            if(edge==MACHINE_PHI2_RISE && t==1 && s.internal_bus.bits==0x78 && !s.address_bus.drive_mask) dad_t1=1;
            if(edge==MACHINE_PHI2_RISE && t==2 && s.alu_left.bits==0x34 && s.alu_right.bits==0x78) dad_t2=1;
            if(edge==MACHINE_PHI2_RISE && t==3 && s.alu_active && s.l.bits==0xac) dad_t3=1;
        }
    }
    assert(dad_t1 && dad_t2 && dad_t3);
    /* Write to ROM must fail atomically at T3 PHI1_RISE before wr_n drops low. */
    assert(e==MACHINE_READ_ONLY);
    machine_observe(m,&after);
    assert(memcmp(&before,&after,sizeof(before))==0);
    assert(after.cycle==MACHINE_MEMORY_WRITE && after.tstate==3 && after.next_edge==MACHINE_PHI1_RISE && after.wr_n==1);
    machine_destroy(m);
}
int main(void)
{
    fetch_edges();every_opcode();independent_reset();dad_and_write_edges();puts("256 opcodes, timing, delayed ALU, reset, isolation: passed");return 0;
}
