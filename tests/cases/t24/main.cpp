#include <cstdio>

// 用「任何平台都不会定义的保留名宏」触发平台宏警告：既不依赖 __linux__ / _WIN32
// 这类真实平台宏（那会让本用例在对应平台的 CI 上天然失败），又能走同一条
// checkName 分支（mi==null 且为保留名 -> "condition tests '...', which this platform does not define"）。
#ifdef __ALGOCOPY_HOST__
static const char* kOs = "host";
#else
static const char* kOs = "other";
#endif

int main() {
  std::printf("%s\n", kOs);
  return 0;
}
