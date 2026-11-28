#pragma once
#include <format>
#include <string>

struct Point {
  int x;
  int y;
};

template <>
struct std::formatter<Point> {
  constexpr auto parse(std::format_parse_context& ctx) { return ctx.begin(); }

  auto format(const Point& p, std::format_context& ctx) const {
    return std::format_to(ctx.out(), "({}, {})", p.x, p.y);
  }
};

inline int unused_in_point_header() { return 1; }
