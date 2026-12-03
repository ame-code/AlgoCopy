// 只验证 -U 有没有被转发到 --verify，因此刻意不 include 任何系统头：
// 一旦引入 <cstdio> 之类，__GNUC__ 会被 glibc 的 VARARGS 宏依赖，两版都红，失去区分度。
// 必须配 --keep-conditions：不带它的话，这段在 __GNUC__ 未定义时整段被裁掉，
// 输出里什么都不剩，同样测不出东西。
int main() {
#ifdef __GNUC__
#error "__GNUC__ still defined: -U was not forwarded to verify"
#endif
  for (volatile int i = 0; i < 1; ++i) {
  }
  return 0;
}
