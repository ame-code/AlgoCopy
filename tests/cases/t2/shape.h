#pragma once

namespace geo {

struct Circle {
  double r = 1.0;
};

inline double area(const Circle& c) { return 3.14159 * c.r * c.r; }

}  // namespace geo
