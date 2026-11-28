#include <cstdio>
#include "side.h"

#define UNUSED_MACRO 42
#define USED_MACRO(v) ((v) + 1)

[[maybe_unused]] static int helper_unused(int v) { return v - 1; }

int main() {
  std::printf("%d %d\n", USED_MACRO(1), c_answer());
  return 0;
}
