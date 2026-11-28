#pragma once
#include <cmath>

namespace geo {

inline double area(const struct Circle& c);

template <typename T>
T twice(T v) { return v + v; }

double unused_geo(double x) { return std::sqrt(x); }

}  // namespace geo
