#pragma once
#include <vector>

inline int sum_all(const std::vector<int>& v) {
  int s = 0;
  for (int x : v) s += x;
  return s;
}

inline int never_called() { return -1; }
