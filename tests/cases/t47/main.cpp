#include "shape.h"
#include <iostream>
int main() {
  Box b("hello");
  std::cout << add(1, 2) << ' ' << twice(3) << ' ' << probe() << ' ' << b.v.size() << std::endl;
  return 0;
}