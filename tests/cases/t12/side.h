#pragma once
#include <cstdio>

struct Banner {
  Banner() { std::puts("banner"); }
};

static Banner banner;

extern "C" {
inline int c_answer() { return 41; }
}
