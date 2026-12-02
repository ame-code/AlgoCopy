#pragma once
#include <string>
#include <vector>

namespace algocopy {

// 一条用户可见的问题；文本已带源码位置并格式化完毕。
struct Diagnostic {
  std::string file;
  unsigned line = 0;
  unsigned column = 0;
  std::string message;
  std::string to_string() const;
};

// 按绝对路径与固定格式渲染 clang 诊断的位置串。
std::string formatLocation(const std::string& file, unsigned line, unsigned column);

}  // namespace algocopy
