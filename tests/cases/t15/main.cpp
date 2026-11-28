#include <cstdio>
#include "shared.h"
#include "left.h"
#include "right.h"

int main() {
  std::printf("%d\n", left() + right() + shared());
  return 0;
}
