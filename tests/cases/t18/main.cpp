#include <bits/stdc++.h>
#include "graph.h"

using namespace graph;

int main() {
  int n = 4;
  std::vector<std::vector<Edge>> g(n);
  g[0].push_back({1, 5});
  g[0].push_back({2, 1});
  g[2].push_back({1, 1});
  g[1].push_back({3, 2});
  auto d = dijkstra(g, 0);
  for (int i = 0; i < n; ++i) std::printf("%lld%c", d[i], i + 1 == n ? '\n' : ' ');
  return 0;
}
