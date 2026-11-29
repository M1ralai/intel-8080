/* CP/M diagnostic harness. Loads RAM through an actual 8080 copy routine;
 * no private state setters, memory patches, or instruction shortcuts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "machine.h"

int main(int argc, char **argv)
{
    uint8_t program[24576], boot[256]={0};
    const uint8_t copy[]={0x31,0,0x90,0x21,0,0xa0,0x11,0,1,0x01,0,0,
                          0x7e,0x12,0x23,0x13,0x0b,0x78,0xb1,0xc2,0x2c,0,
                          0x21,0xd3,0xfe,0x22,0,0x9f,0x3e,0xc9,0x32,2,0x9f,0xc3,0,1};
    FILE *file;
    size_t length;
    machine *m=NULL;
    struct machine_memory_region region={0,256,MACHINE_ROM,0};
    struct machine_io_region io={0,256,1};
    struct machine_inputs in={0};
    struct machine_snapshot s;
    enum machine_error err=MACHINE_OK;
    uint64_t n, limit=3000000000ull;
    int entered=0,finished=0,failed=0;
    char message[4096]; size_t used=0;
    if(argc<2 || argc>3) { fprintf(stderr,"usage: %s diagnostic.COM [max_edges]\n",argv[0]); return 2; }
    if(argc==3) limit=strtoull(argv[2],NULL,10);
    file=fopen(argv[1],"rb"); if(!file) { perror(argv[1]); return 2; }
    length=fread(program,1,sizeof(program),file);
    if(ferror(file) || !length || fgetc(file)!=EOF) { fclose(file); return 2; }
    fclose(file);
    boot[0]=0xc3;boot[1]=0x20;boot[2]=0;
    boot[5]=0xc3;boot[6]=0x00;boot[7]=0x9f;
    memcpy(boot+0x20,copy,sizeof(copy));boot[0x2a]=(uint8_t)length;boot[0x2b]=(uint8_t)(length>>8);
    if(machine_create(&m)) return 2;
    if(machine_map_memory(m,&region) || machine_load_rom(m,0,boot,sizeof(boot))) return 2;
    region.address=0x100;region.size=0x9f00;region.kind=MACHINE_RAM;
    if(machine_map_memory(m,&region)) return 2;
    region.address=0xa000;region.size=0x6000;region.kind=MACHINE_ROM;
    if(machine_map_memory(m,&region) || machine_load_rom(m,0xa000,program,length) || machine_map_io(m,&io)) return 2;
    in.ready=1;in.reset=1;machine_set_inputs(m,&in);
    for(n=0;n<16;++n) if(machine_step(m)) return 2;
    in.reset=0;machine_set_inputs(m,&in);
    for(n=0;n<limit;++n) {
        err=machine_step(m);machine_observe(m,&s);
        if(err) break;
        if(s.cycle==MACHINE_FETCH && s.sync && s.address_bus.value.bits==0x100) entered=1;
        if(entered && s.cycle==MACHINE_FETCH && s.sync && s.address_bus.value.bits==0) { finished=1;break; }
        for(unsigned j=0;j<s.event_count;++j) if(s.events[j].kind==MACHINE_EVENT_WRITE && s.events[j].cycle==MACHINE_OUTPUT) {
            if(s.c.bits==2) {
                char c=(char)s.e.bits; putchar(c); if(used<sizeof(message)-1) message[used++]=c;
            } else if(s.c.bits==9) {
                unsigned address=(s.d.bits<<8)|s.e.bits;
                for(unsigned k=0;k<4096;++k) {
                    machine_value v;
                    if(machine_peek(m,(uint16_t)(address+k),&v) || v.known!=255) { failed=1;break; }
                    if(v.bits=='$') break;
                    putchar((char)v.bits);if(used<sizeof(message)-1) message[used++]=(char)v.bits;
                }
            }
            fflush(stdout);
        }
        if(s.halted) break;
    }
    message[used]=0;
    fprintf(stderr,"\n%s: %s, instructions=%llu edges=%llu PC=%04x opcode=%02x phase=%u T=%u\n",argv[1],machine_error_string(err),(unsigned long long)s.instructions,(unsigned long long)n,s.pc.bits,s.opcode,s.next_edge,s.tstate);
    if(strstr(message,"ERROR") || strstr(message,"FAILED")) failed=1;
    machine_destroy(m);
    return err || !finished || failed ? 1:0;
}
