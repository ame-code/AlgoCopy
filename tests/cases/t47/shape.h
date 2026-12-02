#pragma once
#include <string>
#include <vector>
template <class T>
concept Addable = requires(T a, T b) { a + b; };
template <Addable T> T add(T a, T b) { return a + b; }
template <class T> requires Addable<T> T twice(T v) { return v + v; }
inline int probe() { static_assert(Addable<int>); return 1; }
template <class T> struct Box { T v; Box(T t) : v(t) {} };
Box(const char*) -> Box<std::string>;