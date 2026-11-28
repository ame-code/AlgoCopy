#pragma once
#include <cstdio>

#define DBG(x) std::printf("%s\n", x)

inline void dump_state(int v) { DBG("dump"); }
