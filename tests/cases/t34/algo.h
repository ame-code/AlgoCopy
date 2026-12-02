#pragma once
#include <algorithm>
#include <vector>

namespace algo {

inline long long sum_of(std::vector<long long>& v) {
  std::sort(v.begin(), v.end());
  long long s = 0;
  for (long long x : v) s += x;
  return s;
}

inline long long unused_median(std::vector<long long>& v) { return v[v.size() / 2]; }

}  // namespace algo
