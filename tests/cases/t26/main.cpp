#include <cstdio>
#include "vec.h"

namespace {
int hidden_sum(const Vec& v) { return v.x + v.y; }
int unused_helper(const Vec& v) { return v.x - v.y; }
}  // namespace

int main() {
  const Vec c = Vec{2, 3} + Vec{4, 5};
  std::printf("%d\n", hidden_sum(c));
  return 0;
}
