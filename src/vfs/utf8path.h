#pragma once

#include <filesystem>
#include <string>

namespace algocopy {

// 把工具内部世界的路径（始终是 UTF-8，例如直接来自 argv 或 source manager）
// 转成文件系统 API 打得开的形式。窄字符重载会用 ANSI 代码页解码 UTF-8 字节，
// 遇到任何非 ASCII 目录（如 E:/work/出算法题/2026冬选）就会失败。
inline std::filesystem::path pathOf(const std::string& utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

}  // namespace algocopy
