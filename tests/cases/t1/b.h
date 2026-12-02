#pragma once
int f(int x);
inline int g(int x) { return f(x) + 1; }
