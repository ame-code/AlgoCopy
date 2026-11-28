#include <cstdio>
#include "lib.h"

namespace outer::inner {
struct Point { int x; int y; };
inline int dot(const Point& a, const Point& b) { return a.x + b.y; }
int unused_inner() { return 0; }
}

using namespace outer::inner;
using outer::inner::Point;

int main() {
  Point p{1, 2};
  Point q{3, 4};
  std::printf("%d\n", dot(p, q) + lib::value());
  return 0;
}
