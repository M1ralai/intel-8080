#ifndef INTEL8080_ALU_H
#define INTEL8080_ALU_H
#include "logic.h"
enum { FLAG_C = 1, FLAG_P = 4, FLAG_AC = 16, FLAG_Z = 64, FLAG_S = 128 };
enum alu_operation { ALU_ADD, ALU_ADC, ALU_SUB, ALU_SBB, ALU_AND, ALU_XOR, ALU_OR, ALU_CMP,
                     ALU_INR, ALU_DCR, ALU_DAA, ALU_RLC, ALU_RRC, ALU_RAL, ALU_RAR };
struct alu_result { value result, flags; };
struct alu_result alu_run(enum alu_operation op, value a, value b, value flags);
#endif
