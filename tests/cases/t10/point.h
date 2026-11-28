#pragma once
#include <format>

struct Point {
  int x = 0;
  int y = 0;
};

template <>
struct std::formatter<Point> {
  constexpr auto parse(std::format_parse_context& ctx) { return ctx.begin(); }
  auto format(const Point& p, std::format_context& ctx) const {
    return std::format_to(ctx.out(), "({}, {})", p.x, p.y);
  }
};

inline int unused_helper(int v) { return v * 3; }
