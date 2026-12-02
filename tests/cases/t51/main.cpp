#include "h.hpp"
#include <cstdio>

int main() {
  std::vector<int> v{1, 2, 3, 4};
  std::printf("%d\n", sum_all(v));
  return 0;
}
