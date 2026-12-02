#pragma once

template <typename T>
T maxval(T a, T b) { return a > b ? a : b; }

template <typename T>
T total(int n) { T s = 0; for (int i = 1; i <= n; ++i) s += i; return s; }

inline int factorial(int n) { return n <= 1 ? 1 : n * factorial(n - 1); }

template <typename T> T unused_template(T v) { return v; }

