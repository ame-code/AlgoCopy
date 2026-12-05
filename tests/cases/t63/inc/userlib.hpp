#ifndef USERLIB_HPP
#define USERLIB_HPP

#include <cstdio>
#include <vector>

inline int userlib_sum(const std::vector<int>& v) {
  int sum = 0;
  for (const int x : v) sum += x;
  return sum;
}

#endif
