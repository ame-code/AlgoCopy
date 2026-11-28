#include <bits/stdc++.h>
#include "util.h"
#include "shape.h"

#define SQUARE(x) ((x) * (x))

using namespace geo;

int unused_helper(int a) { return a + 1; }

int main() {
  Circle c;
  c.r = 2.0;
  std::vector<int> v{1, 2, 3};
  std::cout << SQUARE(area(c)) + v[0] << std::endl;
  return 0;
}
