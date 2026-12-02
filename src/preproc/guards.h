#pragma once

#include <cstdio>
#include <map>
#include <cstdlib>
#include <string>
#include <vector>

#include "vfs/filebytes.h"

namespace algocopy {

constexpr char kNewline = static_cast<char>(0x0A);

inline bool isSpaceChar(char c) {
  return c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0D;
}

inline std::string trimSpaces(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && isSpaceChar(s[b])) ++b;
  while (e > b && isSpaceChar(s[e - 1])) --e;
  return s.substr(b, e - b);
}

inline bool startsWithText(const std::string& s, const char* prefix) {
  return s.rfind(prefix, 0) == 0;
}

inline std::string firstToken(const std::string& s) {
  size_t e = 0;
  while (e < s.size() && !isSpaceChar(s[e])) ++e;
  return s.substr(0, e);
}

inline bool isCommentOrBlank(const std::string& t) {
  return t.empty() || startsWithText(t, "//") || startsWithText(t, "/*") ||
         startsWithText(t, "*") || startsWithText(t, "*/");
}

struct HeaderGuard {
  std::string macro;  // 即 #ifndef macro / #define macro 中的宏名
  bool pragma_once = false;
  bool guarded() const { return !macro.empty() || pragma_once; }
};

inline HeaderGuard scanHeaderGuard(const std::string& path) {
  HeaderGuard guard;
  const std::string* text = FileStore::instance().get(path);
  if (!text) return guard;
  std::vector<std::string> lines;
  std::string line;
  for (const char ch : *text) {
    if (ch == kNewline) {
      lines.push_back(line);
      line.clear();
    } else {
      line.push_back(ch);
    }
  }
  lines.push_back(line);
  for (size_t i = 0; i < lines.size(); ++i) {
    const std::string t = trimSpaces(lines[i]);
    if (isCommentOrBlank(t)) continue;
    if (!startsWithText(t, "#")) return guard;
    const std::string rest = trimSpaces(t.substr(1));
    if (startsWithText(rest, "pragma")) {
      if (rest.find("once") != std::string::npos) guard.pragma_once = true;
      continue;
    }
    if (!startsWithText(rest, "ifndef")) return guard;
    const std::string name = trimSpaces(rest.substr(6));
    if (name.empty()) return guard;
    for (size_t j = i + 1; j < lines.size(); ++j) {
      const std::string next = trimSpaces(lines[j]);
      if (isCommentOrBlank(next)) continue;
      if (!startsWithText(next, "#define")) return guard;
      // 守卫宏可能带值（#define X 1）；只有第一个 token 才是宏名。
      if (firstToken(trimSpaces(next.substr(7))) == name) guard.macro = name;
      return guard;
    }
    return guard;
  }
  return guard;
}

// 结果会缓存：翻译单元里每一行 include 都会去探测同一个系统头，
// 不缓存的话每次探测都要重扫整个文件。
//
// 缓存是进程级的，所以 `--watch` 在同一进程里反复展开时必须显式清空：
// 否则把「有守卫的头」改成「无守卫的头」后，重复包含判断仍停在第一轮的结论上。
// 放在独立函数里，clear 和 headerGuardOf 才拿到同一份缓存。
inline std::map<std::string, HeaderGuard>& headerGuardCache() {
  static std::map<std::string, HeaderGuard> cache;
  return cache;
}

inline void clearHeaderGuardCache() { headerGuardCache().clear(); }

inline HeaderGuard headerGuardOf(const std::string& path) {
  std::map<std::string, HeaderGuard>& cache = headerGuardCache();
  const auto it = cache.find(path);
  if (it != cache.end()) return it->second;
  const HeaderGuard guard = scanHeaderGuard(path);
  cache.emplace(path, guard);
  return guard;
}

}  // namespace algocopy
