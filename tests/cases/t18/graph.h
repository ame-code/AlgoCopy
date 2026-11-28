#pragma once
#include <vector>
#include <queue>

namespace graph {

constexpr long long kInf = (1LL << 60);

struct Edge {
  int to;
  long long w;
};

inline std::vector<long long> dijkstra(const std::vector<std::vector<Edge>>& g, int src) {
  std::vector<long long> dist(g.size(), kInf);
  using P = std::pair<long long, int>;
  std::priority_queue<P, std::vector<P>, std::greater<P>> pq;
  dist[src] = 0;
  pq.push({0, src});
  while (!pq.empty()) {
    auto [d, v] = pq.top();
    pq.pop();
    if (d != dist[v]) continue;
    for (const Edge& e : g[v]) {
      if (dist[e.to] > d + e.w) {
        dist[e.to] = d + e.w;
        pq.push({dist[e.to], e.to});
      }
    }
  }
  return dist;
}

inline int unused_helper(int x) { return x * 3; }

}  // namespace graph
