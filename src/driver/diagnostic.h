#pragma once
#include <string>

namespace algocopy {

// 按绝对路径与固定格式渲染 clang 诊断的位置串。
std::string formatLocation(const std::string& file, unsigned line, unsigned column);

}  // namespace algocopy
