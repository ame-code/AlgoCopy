// 与 t60/t58 的区别只有一处：-I 和 -D 都写成「选项 + 空格 + 值」的分离式。
// 连写的 -Idir 只是若干写法之一，harness 若只按 startsWith("-I") 挑参数，
// 分离式会被挑中却丢掉后面的目录，用例就会在这里暴露出来。
#if __has_include("dep.hpp")
#include "dep.hpp"
#endif

#ifndef ALGOLOCAL
#error "ALGOLOCAL missing: the separated -D was not forwarded to verify"
#endif

int main() {
  return sep_value() == 40 ? 0 : 1;
}
