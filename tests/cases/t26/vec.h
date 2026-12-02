#pragma once
struct Vec {
  int x;
  int y;
};

inline Vec operator+(const Vec& a, const Vec& b) { return Vec{a.x + b.x, a.y + b.y}; }
