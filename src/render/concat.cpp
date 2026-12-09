#include "render/render.h"

#include <clang/Basic/SourceManager.h>

#include <string>
#include <vector>

#include "preproc/guards.h"
#include "vfs/filebytes.h"

namespace algocopy {
namespace {

using namespace clang;

// 判断某一行是否只包含一条 #pragma once 指令。
bool isPragmaOnceLine(const std::string& line) {
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  if (i >= line.size() || line[i] != '#') return false;
  ++i;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  const std::string kw = "pragma";
  if (line.compare(i, kw.size(), kw) != 0) return false;
  i += kw.size();
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  const std::string once = "once";
  if (line.compare(i, once.size(), once) != 0) return false;
  i += once.size();
  while (i < line.size()) {
    const char ch = line[i];
    if (ch != ' ' && ch != '\t' && ch != '\r' && ch != 0x0C) return false;
    ++i;
  }
  return true;
}

// 去掉文本中的 #pragma once 行（保留其余原文与换行）。
std::string stripPragmaOnceLines(std::string text) {
  std::string out;
  out.reserve(text.size());
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    const bool has_newline = end != std::string::npos;
    const std::string line = text.substr(pos, has_newline ? end - pos : std::string::npos);
    if (!isPragmaOnceLine(line)) {
      out += line;
      if (has_newline) out.push_back('\n');
    }
    if (!has_newline) break;
    pos = end + 1;
  }
  return out;
}

bool isBlankChar(char c) { return c == ' ' || c == '\t'; }

// 判断 include 指令里的文件名是不是绝对路径（Windows 盘符、UNC 或以分隔符开头）。
bool looksAbsoluteName(const std::string& p) {
  if (p.empty()) return false;
  if (p[0] == '/' || p[0] == '\\') return true;
  if (p.size() >= 2 && p[1] == ':' &&
      ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')))
    return true;
  return false;
}

std::string dirOfPath(const std::string& p) {
  const size_t slash = p.find_last_of("/\\");
  return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
}

// 解析 text[from, to) 这一行是否恰为一条 include 指令，取出是否尖括号与文件名。
// 允许行尾有空白、\r 以及 //... 或 /*...*/ 注释（这样 "#include \"x.hpp\" // 描述"
// 也能被识别并内联）。只认整行指令，因此条件里的 __has_include("...") 不会被误判。
bool parseIncludeDirective(const std::string& text, size_t from, size_t to, bool& angled,
                           std::string& name) {
  size_t i = from;
  while (i < to && isBlankChar(text[i])) ++i;
  if (i >= to || text[i] != '#') return false;
  ++i;
  while (i < to && isBlankChar(text[i])) ++i;
  const std::string kw = "include";
  if (to - i < kw.size() || text.compare(i, kw.size(), kw) != 0) return false;
  i += kw.size();
  if (i >= to || !isBlankChar(text[i])) return false;  // 需要至少一个空白分隔
  while (i < to && isBlankChar(text[i])) ++i;
  if (i >= to) return false;
  const char open = text[i];
  if (open != '"' && open != '<') return false;
  angled = open == '<';
  const char close = angled ? '>' : '"';
  ++i;
  const size_t begin = i;
  while (i < to && text[i] != close) ++i;
  if (i >= to) return false;  // 没有闭合
  name = text.substr(begin, i - begin);
  ++i;
  while (i < to && (isBlankChar(text[i]) || text[i] == '\r')) ++i;
  if (i >= to || text[i] == '\n') return true;
  if (text[i] == '/' && i + 1 < to && (text[i + 1] == '/' || text[i + 1] == '*')) return true;
  return false;
}

// 为 #pragma once 头生成一个稳定的宏守卫名（FNV-1a 64 位），用于「同一头在多处内联」
// 时在编译期去重：多次内联的字面副本共享同一守卫宏，第一份生效、其余跳过。
std::string synthGuardName(const std::string& path) {
  unsigned long long h = 1469598103934665603ULL;
  for (unsigned char c : path) {
    h ^= static_cast<unsigned long long>(c);
    h *= 1099511628211ULL;
  }
  static const char* hex = "0123456789abcdef";
  std::string s = "ALGOCOPY_INLINE_";
  for (int shift = 60; shift >= 0; shift -= 4) s.push_back(hex[(h >> shift) & 0xF]);
  return s;
}

// --keep-conditions 的兜底渲染：把本地 include 就地内联成自包含单文件。
//
// 设计要点：不再做「文本级去重」（在条件分支下用「先到先得」删除后续包含会把
// 仍有效的无条件包含误删）。改为「每个本地 include 就地展开」：
//   - 有宏守卫的头原样保留其 #ifndef/#define/#endif，重复内联由守卫自身去重；
//   - #pragma once 的头用合成守卫包一层，多份副本在编译期自然折叠为一份；
//   - 无守卫头按原语义重复展开。
// 这样无论同一头出现在非激活分支、#if/#else 两支、还是非激活分支之外的普通
// 位置，结果都自包含且不会因为处理顺序而丢掉有效定义。
class Concat {
 public:
  explicit Concat(const RenderInput& in) : in_(in) {
    if (in_.include_dirs != nullptr) include_dirs_ = *in_.include_dirs;
  }

  std::string run() {
    const FileID main_fid = in_.sm->getMainFileID();
    if (main_fid.isInvalid()) return std::string();
    std::string path;
    if (auto entry = in_.sm->getFileEntryRefForID(main_fid))
      path = normalizePath(entry->getName().str());
    if (path.empty()) return std::string();
    const std::string* text = FileStore::instance().get(path);
    if (text == nullptr) return std::string();
    std::string out = expandText(path, *text, 0);
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    if (!out.empty()) out.push_back('\n');
    return out;
  }

 private:
  // 逐行展开：本地 include 内联成目标文件内容，其余原样。深度限制避免病态包含。
  std::string expandText(const std::string& path, const std::string& text, int depth) {
    if (depth > 64) return text;
    std::string out;
    size_t pos = 0;
    while (pos < text.size()) {
      const size_t nl = text.find('\n', pos);
      const size_t line_end = nl == std::string::npos ? text.size() : nl + 1;
      bool angled = false;
      std::string name;
      if (parseIncludeDirective(text, pos, line_end, angled, name)) {
        const std::string resolved = resolveInclude(path, name, angled);
        if (!resolved.empty()) {
          std::string inc = inlineHeader(resolved, depth + 1);
          if (!inc.empty()) {
            out += inc;
            if (out.back() != '\n') out.push_back('\n');
            pos = line_end;
            continue;
          }
        }
      }
      out.append(text, pos, line_end - pos);
      pos = line_end;
    }
    return stripPragmaOnceLines(std::move(out));
  }

  std::string inlineHeader(const std::string& resolved, int depth) {
    const std::string* text = FileStore::instance().get(resolved);
    if (text == nullptr) return std::string();
    std::string child = expandText(resolved, *text, depth);
    const HeaderGuard guard = headerGuardOf(resolved);
    if (!guard.macro.empty()) return child;  // 宏守卫头：自身守卫负责去重
    if (guard.pragma_once) return synthGuard(resolved, child);
    return child;  // 无守卫头：重复包含的语义就是重复展开
  }

  std::string synthGuard(const std::string& path, const std::string& content) {
    const std::string macro = synthGuardName(path);
    std::string out = "#ifndef " + macro + "\n#define " + macro + "\n";
    out += content;
    if (out.back() != '\n') out.push_back('\n');
    out += "#endif\n";
    return out;
  }

  bool isReadable(const std::string& path) {
    return FileStore::instance().get(path) != nullptr;
  }

  // 解析 include 目标：绝对名直接用；引号包含先按包含文件所在目录查找，再按 -I 目录；
  // 尖括号只在 -I（用户 include 目录）里查找——找不到就当系统头保留原样。
  std::string resolveInclude(const std::string& parentPath, const std::string& name, bool angled) {
    if (looksAbsoluteName(name)) {
      const std::string p = normalizePath(name);
      return isReadable(p) ? p : std::string();
    }
    if (!angled) {
      const std::string p = normalizePath(dirOfPath(parentPath) + "/" + name);
      if (isReadable(p)) return p;
    }
    for (const std::string& dir : include_dirs_) {
      if (dir.empty()) continue;
      const std::string p = normalizePath(dir + "/" + name);
      if (isReadable(p)) return p;
    }
    return std::string();
  }

  const RenderInput& in_;
  std::vector<std::string> include_dirs_;
};

}  // namespace

std::string renderConcatTranslationUnit(const RenderInput& in) {
  if (in.sm == nullptr || in.includes == nullptr) return std::string();
  Concat concat(in);
  return concat.run();
}

}  // namespace algocopy
