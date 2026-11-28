#ifndef __INTEL_8080_ALU_
#define __INTEL_8080_ALU_

typedef struct alu alu;
alu *make_alu();
void destroy_alu(alu* alu);

#endif
