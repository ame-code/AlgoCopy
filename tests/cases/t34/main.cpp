#include <cstdio>
#include <vector>
#include "algo.h"

int main() {
  int n = 0;
  if (std::scanf("%d", &n) != 1) return 0;
  std::vector<long long> v(n);
  for (int i = 0; i < n; ++i) std::scanf("%lld", &v[i]);
  std::printf("%lld\n", algo::sum_of(v));
  return 0;
}
