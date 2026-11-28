#include <cstdio>

#ifdef __linux__
static const char* kOs = "linux";
#else
static const char* kOs = "other";
#endif

int main() {
  std::printf("%s\n", kOs);
  return 0;
}
