#pragma once

namespace geo {
namespace detail {
int unused_detail(int v) { return v * 5; }
}

class Shape {
 public:
  void scale(int k) { w_ *= k; h_ *= k; }
  int area() const { return w_ * h_; }
  int perimeter() const { return 2 * (w_ + h_); }
 private:
  int w_ = 2;
  int h_ = 3;
};

inline int unused_global = 9;
}
