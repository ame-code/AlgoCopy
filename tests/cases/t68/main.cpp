#ifdef USE_EXTRA
#include "extra.hpp"
#endif

int main() {
#ifdef USE_EXTRA
  return extra_val() != 5;
#else
  return 0;
#endif
}
