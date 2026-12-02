#include <cstdio>
#include "point.h"

int main() {
  Point p{3, 4};
#if defined(__cpp_lib_format) && __cpp_lib_format >= 201907L
  std::string s = std::format("{}", p);
#else
  std::string s = "(fallback)";
#endif
#ifdef LOCAL
  std::printf("local\n");
#endif
  std::printf("%s\n", s.c_str());
  return 0;
}
