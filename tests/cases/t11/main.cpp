#include <cstdio>
#include "limits.h"

int main() {
#ifdef ONLINE_JUDGE
  std::printf("%d\n", LIMIT * 2);
#else
  std::printf("%d\n", LIMIT + 1);
#endif
  return 0;
}
