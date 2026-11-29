#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "machine.h"

static struct machine_inputs in;
static machine *boot(const uint8_t *rom, size_t size, int ports)
{
    machine *m;
    struct machine_memory_region r = {0,0x1000,MACHINE_ROM,0};
    struct machine_io_region io = {0,256,1};
    unsigned i;
    assert(machine_create(&m)==MACHINE_OK);
    assert(machine_map_memory(m,&r)==MACHINE_OK);
    assert(machine_load_rom(m,0,rom,size)==MACHINE_OK);
    r.address=0x1000; r.size=0xf000; r.kind=MACHINE_RAM;
    assert(machine_map_memory(m,&r)==MACHINE_OK);
    if(ports) assert(machine_map_io(m,&io)==MACHINE_OK);
    memset(&in,0,sizeof(in)); in.reset=1; in.ready=1;
    assert(machine_set_inputs(m,&in)==MACHINE_OK);
    for(i=0;i<16;++i) assert(machine_step(m)==MACHINE_OK);
    in.reset=0; assert(machine_set_inputs(m,&in)==MACHINE_OK);
    return m;
}
static struct machine_snapshot step(machine *m)
{
    struct machine_snapshot s;
    enum machine_error e=machine_step(m);
    machine_observe(m,&s);
    if(e) fprintf(stderr,"error=%s pc=%04x op=%02x t=%u cycle=%u edge=%u\n",machine_error_string(e),s.pc.bits,s.opcode,s.tstate,s.cycle,s.next_edge);
    assert(e==MACHINE_OK); return s;
}
static struct machine_snapshot halt(machine *m)
{
    struct machine_snapshot s;
    unsigned i;
    for(i=0;i<100000;++i) { s=step(m); if(s.halted) return s; }
    assert(!"timeout"); return s;
}
static void stack_and_exchange(void)
{
    /* LXI SP,8000; LXI H,1234; PUSH H; LXI H,5678; XTHL; POP D;
       XCHG; DAD D; SHLD 2000; LXI H,0; LHLD 2000; HLT */
    const uint8_t rom[]={0x31,0,0x80,0x21,0x34,0x12,0xe5,0x21,0x78,0x56,0xe3,0xd1,
                         0xeb,0x19,0x22,0,0x20,0x21,0,0,0x2a,0,0x20,0x76};
    machine *m=boot(rom,sizeof(rom),0);
    struct machine_snapshot s=halt(m);
    assert(s.h.bits==0x68 && s.l.bits==0xac);
    assert(s.d.bits==0x12 && s.e.bits==0x34);
    assert(s.sp.bits==0x8000);
    machine_destroy(m);
}
static void call_and_alias(void)
{
    uint8_t rom[64]={0x31,0,0x80,0x3e,1,0xdd,0x20,0,0xcb,0x10,0};
    machine *m;
    struct machine_snapshot s;
    rom[0x10]=0x76; rom[0x20]=0x3c; rom[0x21]=0xd9;
    m=boot(rom,sizeof(rom),0); s=halt(m);
    assert(s.a.bits==2 && s.sp.bits==0x8000 && s.instructions==7);
    machine_destroy(m);
}
static void unknown_branch(void)
{
    const uint8_t rom[]={0xca,0,0,0x76};
    machine *m=boot(rom,sizeof(rom),0);
    struct machine_snapshot before,after;
    enum machine_error e=MACHINE_OK;
    unsigned i;
    for(i=0;i<100 && !e;++i) { machine_observe(m,&before); e=machine_step(m); }
    assert(e==MACHINE_INDETERMINATE);
    machine_observe(m,&after); assert(memcmp(&before,&after,sizeof(before))==0);
    assert(machine_step(m)==MACHINE_INDETERMINATE);
    machine_destroy(m);
}
static void external_retry(void)
{
    const uint8_t rom[]={0xdb,3,0xd3,4,0x76};
    machine *m=boot(rom,sizeof(rom),1);
    struct machine_snapshot s,before,after;
    unsigned i,writes=0;
    int conflicted=0;
    for(i=0;i<2000;++i) {
        machine_observe(m,&s);
        if(s.cycle==MACHINE_INPUT && s.dbin) {
            in.devices[0]=(struct machine_driver){{0xa5,255},255};
            in.devices[1]=(struct machine_driver){{0xa4,255},255};
        } else memset(in.devices,0,sizeof(in.devices));
        assert(machine_set_inputs(m,&in)==MACHINE_OK);
        s=step(m);
        if(s.data_bus.conflict_mask==1) conflicted=1;
        for(unsigned j=0;j<s.event_count;++j) if(s.events[j].kind==MACHINE_EVENT_WRITE) {
            ++writes; assert(s.events[j].address.bits==0x0404);
            assert(s.events[j].data.known==254 && s.events[j].data.bits==0xa4);
        }
        if(s.halted) break;
    }
    assert(conflicted && writes==1 && s.a.known==254); machine_destroy(m);
    /* An external instruction fetch can fail with X, then succeed on retry. */
    {
        struct machine_memory_region r={0,65536,MACHINE_EXTERNAL,1};
        assert(machine_create(&m)==MACHINE_OK); assert(machine_map_memory(m,&r)==MACHINE_OK);
        memset(&in,0,sizeof(in)); in.reset=1; in.ready=1; machine_set_inputs(m,&in);
        for(i=0;i<16;++i) step(m);
        in.reset=0; machine_set_inputs(m,&in);
        for(i=0;i<100;++i) {
            machine_observe(m,&before);
            if(machine_step(m)==MACHINE_INDETERMINATE) break;
        }
        assert(i<100); machine_observe(m,&after); assert(memcmp(&before,&after,sizeof(before))==0);
        in.devices[0]=(struct machine_driver){{0x76,255},255}; machine_set_inputs(m,&in);
        s=step(m); assert(s.instruction.bits==0x76); machine_destroy(m);
    }
}
static void wait_and_hold(void)
{
    const uint8_t rom[]={0,0,0x76};
    machine *m=boot(rom,sizeof(rom),0);
    struct machine_snapshot s;
    unsigned i;
    in.ready=0; machine_set_inputs(m,&in);
    for(i=0;i<40;++i) s=step(m);
    assert(s.wait && s.instructions==0 && s.pc.bits==1);
    in.ready=1; in.hold=1; machine_set_inputs(m,&in);
    for(i=0;i<40;++i) s=step(m);
    assert(s.hlda && !s.address_bus.drive_mask && !s.data_bus.drive_mask);
    in.hold=0; machine_set_inputs(m,&in); s=halt(m); assert(s.instructions==3);
    machine_destroy(m);
}
static void interrupt(void)
{
    uint8_t rom[64]={0x31,0,0x80,0xfb,0x00,0x76};
    machine *m;
    struct machine_snapshot s;
    unsigned i;
    rom[0x38]=0x3e;rom[0x39]=0x7f;rom[0x3a]=0x76;
    m=boot(rom,sizeof(rom),0); s=halt(m); assert(s.inte);
    in.interrupt=1;
    for(i=0;i<1000;++i) {
        machine_observe(m,&s);
        in.devices[0]=(struct machine_driver){{0xff,255},(s.cycle==MACHINE_INTERRUPT && s.dbin)?255:0};
        machine_set_inputs(m,&in); s=step(m);
        if(s.halted && !s.inte) break;
    }
    assert(i<1000 && s.a.bits==0x7f && s.sp.bits==0x7ffe);
    machine_destroy(m);
}
static void interrupt_call(void)
{
    uint8_t rom[64]={0x31,0,0x80,0xfb,0,0x76};
    machine *m;
    struct machine_snapshot s;
    machine_value lo,hi;
    unsigned i,reads=0;
    rom[0x30]=0x3e;rom[0x31]=0x6a;rom[0x32]=0x76;
    m=boot(rom,sizeof(rom),0);s=halt(m);
    in.interrupt=1;
    for(i=0;i<1000;++i) {
        static const uint8_t bytes[]={0xcd,0x30,0};
        machine_observe(m,&s);
        in.devices[0]=(struct machine_driver){{bytes[reads<3?reads:2],255},(s.cycle==MACHINE_INTERRUPT && s.dbin)?255:0};
        machine_set_inputs(m,&in);s=step(m);
        for(unsigned j=0;j<s.event_count;++j)
            if(s.events[j].kind==MACHINE_EVENT_READ && s.events[j].cycle==MACHINE_INTERRUPT) ++reads;
        if(s.halted && !s.inte) break;
    }
    assert(reads==3 && s.a.bits==0x6a && s.sp.bits==0x7ffe);
    machine_peek(m,0x7ffe,&lo);machine_peek(m,0x7fff,&hi);
    assert(lo.bits==6 && hi.bits==0 && lo.known==255 && hi.known==255);
    machine_destroy(m);
}
int main(void)
{
    fprintf(stderr,"stack\n"); stack_and_exchange(); fprintf(stderr,"call\n"); call_and_alias(); fprintf(stderr,"unknown\n"); unknown_branch(); fprintf(stderr,"external\n"); external_retry(); fprintf(stderr,"hold\n"); wait_and_hold(); fprintf(stderr,"interrupt\n"); interrupt(); interrupt_call();
    puts("CPU, external devices, retry, waits, hold, interrupts: passed"); return 0;
}
