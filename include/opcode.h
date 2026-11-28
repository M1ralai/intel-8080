#ifndef __INTEL_8080_OPCODE__
#define __INTEL_8080_OPCODE__

typedef struct opcode opcode;
opcode *make_opcode();
void destroy_opcode();

#endif
