#include <cstdio>
#include <format>
#include <string>
#include "point.h"

int main() {
  Point p{3, 4};
  std::string s = std::format("{} at ({}, {})", p, p.x, p.y);
  std::printf("%s\n", s.c_str());
  return 0;
}
