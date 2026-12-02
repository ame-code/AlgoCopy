#pragma once
#include <cstdio>

// C++26 的包索引写法，用来验证 --std=c++26 能被真正传给 Clang。
template <class... Ts>
constexpr auto pick_first(Ts... args) { return args...[0]; }

inline int unused_helper() { return -1; }
