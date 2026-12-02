#include <cstdio>
#include "config.h"

#define MAX(a, b) ((a) > (b) ? (a) : (b))

int main() {
#ifdef DEBUG
  std::printf("debug\n");
#endif
#if MODE == 2
  std::printf("%d\n", MAX(3, 9));
#else
  std::printf("%d\n", now());
#endif
  return 0;
}
