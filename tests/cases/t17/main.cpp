#include <cstdio>
#include "branch.h"

int main() {
#ifdef DEBUG
  std::printf("debug %d\n", branch_only());
#else
  std::printf("release %d\n", branch_only());
#endif
  return 0;
}
