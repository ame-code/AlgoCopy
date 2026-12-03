#include <cstdio>

// 这一行在 --keep-conditions 下会原样留在展开结果里，而它的真假取决于
// 编译器能不能在 -I 指定的目录里找到 dep.hpp。--verify 因此天然依赖 -I 转发：
// 少了 -I，__has_include 变假，dep_value 未声明，verify 直接编译失败。
#if __has_include("dep.hpp")
#include "dep.hpp"
#endif

int main() {
  std::printf("%d\n", dep_value() + 2);
  return 0;
}
