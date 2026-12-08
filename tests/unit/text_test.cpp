// 纯文本工具（src/util/text.*）的单元测试。不依赖 Clang/LLVM，
// 可用任意 C++ 编译器单独编译运行，因此能覆盖集成测试够不到的边界。
#include <cstdio>
#include <cstdlib>
#include <string>

#include "util/text.h"

namespace {

int failures = 0;

void expectEq(const std::string& got, const std::string& want, const char* name) {
  if (got != want) {
    std::printf("FAIL %s: got [%s] want [%s]\n", name, got.c_str(), want.c_str());
    ++failures;
  }
}

void expectTrue(bool ok, const char* name) {
  if (!ok) {
    std::printf("FAIL %s\n", name);
    ++failures;
  }
}

}  // namespace

int main() {
  using algocopy::expandEnv;
  using algocopy::jsonEscape;
  using algocopy::normalizeEol;
  using algocopy::utf8SequenceLength;

  // normalizeEol：CRLF / 单独 CR / LF 一律归一成 LF。
  expectEq(normalizeEol("a\r\nb\rc\n"), "a\nb\nc\n", "normalizeEol mixed");
  expectEq(normalizeEol("no newline"), "no newline", "normalizeEol none");
  expectEq(normalizeEol(""), "", "normalizeEol empty");

  // jsonEscape：转义、控制字符、UTF-8 保留、非法字节替换。
  expectEq(jsonEscape("plain"), "plain", "json plain");
  expectEq(jsonEscape("a\"b\\c"), "a\\\"b\\\\c", "json quote backslash");
  expectEq(jsonEscape(std::string("\n\r\t")), "\\n\\r\\t", "json control");
  expectEq(jsonEscape(std::string("\x01")), "\\u0001", "json low control");
  expectEq(jsonEscape("\xE4\xB8\xAD"), "\xE4\xB8\xAD", "json utf8 preserved");
  expectEq(jsonEscape(std::string("\xFF")), "\\ufffd", "json invalid byte");
  expectEq(jsonEscape(std::string("\xE4\xB8")), "\\ufffd\\ufffd", "json truncated utf8");

  // utf8SequenceLength：长度判定与非法序列识别。
  expectTrue(utf8SequenceLength("A", 0) == 1, "utf8 ascii len");
  expectTrue(utf8SequenceLength("\xE4\xB8\xAD", 0) == 3, "utf8 3byte len");
  expectTrue(utf8SequenceLength(std::string("\xFF"), 0) == 0, "utf8 invalid len");

  // expandEnv：$VAR、${VAR}、%VAR% 与无变量。
#if defined(_WIN32)
  _putenv_s("AC_TEST_VAR", "hello");
#else
  setenv("AC_TEST_VAR", "hello", 1);
#endif
  expectEq(expandEnv("x/$AC_TEST_VAR/y"), "x/hello/y", "expandEnv $VAR");
  expectEq(expandEnv("${AC_TEST_VAR}!"), "hello!", "expandEnv ${VAR}");
  expectEq(expandEnv("%AC_TEST_VAR%!"), "hello!", "expandEnv %VAR%");
  expectEq(expandEnv("no_vars_here"), "no_vars_here", "expandEnv none");

  if (failures == 0) {
    std::printf("all text unit tests passed\n");
    return 0;
  }
  std::printf("%d failure(s)\n", failures);
  return 1;
}
