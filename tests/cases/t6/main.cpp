#include <cstdio>
#include "tmpl.h"

int main() {
  std::printf("%d\n", maxval(3, 7) + total<int>(5));
  std::printf("%d\n", factorial(5));
  return 0;
}
