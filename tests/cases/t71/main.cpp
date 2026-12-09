#ifdef OPT
#include "dep.hpp"
#endif

int main() {
#ifdef OPT
  return value() != 7;
#else
  return 0;
#endif
}
