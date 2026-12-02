#include <cstdio>
#include <utility>

int main() {
  auto [a, b] = std::pair<int, int>{7, 5};
  auto add = [a](int v) { return a + v; };
  int acc = 0;
  for (int i = 0; i < b; ++i) acc += add(i);
  std::printf("%d\n", acc);
  return 0;
}
