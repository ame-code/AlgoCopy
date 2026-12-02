#pragma GCC optimize("O2","unroll-loops")
#pragma GCC target("avx2")
#include <iostream>
inline int work() { return 42; }
int main() { std::cout << work() << std::endl; return 0; }