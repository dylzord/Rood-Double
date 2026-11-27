#pragma once
#include <stdint.h>
enum { PC_COUNT_BARRIERS, PC_COUNT_PASSES, PC_COST_FENCE };
static inline uint64_t pc_cost_begin(void) { return 0; }
static inline void pc_cost_end(int section, uint64_t start) { (void)section; (void)start; }
static inline void pc_cost_count(int counter, unsigned n) { (void)counter; (void)n; }
