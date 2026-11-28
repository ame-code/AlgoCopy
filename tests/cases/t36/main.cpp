#include <cstdio>
#include "ns.h"

using namespace geo;

int main() {
  P p{1, 2};
  std::printf("%d %d\n", used_add(p.x, p.y), p.x);
  return 0;
}
