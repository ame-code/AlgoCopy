#include <cstdio>
#include "shape.h"

int main() {
  geo::Shape s;
  s.scale(2);
  std::printf("%d\n", s.area());
  return 0;
}
