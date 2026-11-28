#include <cstdio>

#define NO_STEP 2
#define TWICE(x) ((x) * NO_STEP)
#define UNUSED_MACRO 7

int main() {
  std::printf("%d\n", TWICE(3));
  return 0;
}
