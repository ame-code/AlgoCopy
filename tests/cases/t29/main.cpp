#include <cstdio>

inline namespace v1 {
int counter() {
  static int calls = 0;
  return ++calls;
}
}  // namespace v1

namespace detail {
int unused_detail() { return 0; }
}  // namespace detail

int main() {
  counter();
  counter();
  std::printf("%d\n", counter());
  return 0;
}
