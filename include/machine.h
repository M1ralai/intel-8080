#ifndef __INTEL_8080_MACHINE__
#define __INTEL_8080_MACHINE__

typedef struct machine machine;

machine *make_machine();
void destroy_machine(machine *machine);

#endif
