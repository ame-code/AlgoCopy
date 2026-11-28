#pragma once

#include <filesystem>
#include <string>

namespace algocopy {

// A path from the tool's world (always UTF-8, e.g. straight out of argv or the
// source manager) to something the file system API can open. The narrow char
// overloads would decode UTF-8 bytes with the ANSI code page and fail on any
// non-ASCII directory such as E:/work/出算法题/2026冬选.
inline std::filesystem::path pathOf(const std::string& utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

}  // namespace algocopy
