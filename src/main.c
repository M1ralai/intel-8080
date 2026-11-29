#include <stdio.h>
#include "machine.h"

int main(void)
{
    /* MVI A,29h; ADI 13h; DAA; HLT */
    const uint8_t rom[] = { 0x3e,0x29,0xc6,0x13,0x27,0x76 };
    struct machine_memory_region region = {0,sizeof(rom),MACHINE_ROM,0};
    struct machine_inputs inputs = {0};
    struct machine_snapshot snapshot;
    machine *m = NULL;
    enum machine_error err = machine_create(&m);
    unsigned i;
    if (err) return 1;
    err = machine_map_memory(m,&region);
    if (!err) err = machine_load_rom(m,0,rom,sizeof(rom));
    inputs.ready=1; inputs.reset=1;
    if (!err) err=machine_set_inputs(m,&inputs);
    for (i=0; !err && i<16; ++i) err=machine_step(m);
    inputs.reset=0;
    if (!err) err=machine_set_inputs(m,&inputs);
    for (i=0; !err && i<10000; ++i) {
        err=machine_step(m);
        machine_observe(m,&snapshot);
        if (snapshot.halted) break;
    }
    if (err) fprintf(stderr,"8080: %s\n",machine_error_string(err));
    else printf("A=%02x known=%02x, instructions=%llu, time=%llu ns\n",
        snapshot.a.bits,snapshot.a.known,(unsigned long long)snapshot.instructions,
        (unsigned long long)snapshot.time_ns);
    machine_destroy(m);
    return err ? 1 : 0;
}
