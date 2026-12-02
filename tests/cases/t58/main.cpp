#include <cstdio>

int main() {
#ifdef LOCAL
  std::printf("local\n");
#else
#error "this case only builds with -DLOCAL, so --verify must pass it on"
#endif
  return 0;
}
