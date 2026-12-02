#include <cstdio>
#include "sub/thing.h"
#include "./sub/thing.h"
#include "sub/../sub/thing.h"

int main() {
  std::printf("%d\n", thing_value());
  return 0;
}
