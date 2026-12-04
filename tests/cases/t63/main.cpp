// 这一个头不是系统头，却能通过 -I 以尖括号形式被引入。
// 它曾经被当成"系统前缀"塞进 PCH：头里的声明进了 AST，预处理器不再重放
// 这些头的内容，第二次运行的展开结果就静默丢掉了 userlib_sum 与它带的
// <cstdio>/<vector>。因此本用例要求在 PCH 缓存就位后重跑，输出必须逐字节不变。
#include <userlib.hpp>

int main() {
  const std::vector<int> v{1, 2, 3};
  std::printf("%d\n", userlib_sum(v));
  return 0;
}
