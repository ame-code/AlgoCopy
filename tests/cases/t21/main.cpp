#include <cstdio>
#include "decl.h"
#include "decl.h"

int step_of(int value) { return value * STEP; }

int main() {
  std::printf("%d\n", step_of(7));
  return 0;
}
