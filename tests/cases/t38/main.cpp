#include <cstdio>

int helper() { return 7; }
int unused_fn() { return 8; }

template <class T>
int call_helper() { return helper(); }

template <char... Cs>
constexpr int parse_digits() { return sizeof...(Cs); }

template <char... Cs>
constexpr auto operator""_d() {
  return parse_digits<Cs...>();
}

int main() {
  std::printf("%d %d\n", call_helper<int>(), (1_d));
  return 0;
}
