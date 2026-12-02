#include <bits/stdc++.h>

int main() {
  int n = 0;
  std::cin >> n;
  std::vector<std::pair<int, int>> intervals;
  intervals.reserve(n);
  for (int i = 0; i < n; i++) intervals.emplace_back(i * 2);
  std::cout << intervals.size();
  return 0;
}
