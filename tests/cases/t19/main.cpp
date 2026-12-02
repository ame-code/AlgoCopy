#include <cstdio>
#ifdef LOCAL
#include "debug.h"
#endif
#include "compute.h"

int main() {
  int r = compute(6, 7);
#ifdef LOCAL
  dump_state(r);
#endif
  std::printf("%d\n", r);
  return 0;
}
