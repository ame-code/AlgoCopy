#include "render/render.h"

#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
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

// 把引号形式的 include 文件名解析成规范化绝对路径：相对名按包含它的文件所在目录解析，
// 与 C 预处理器对 "..." 的查找规则一致。
std::string resolveQuotedInclude(const std::string& parentPath, const std::string& name) {
  if (looksAbsoluteName(name)) return normalizePath(name);
  return normalizePath(dirOfPath(parentPath) + "/" + name);
}

// 判断 text[from, to) 这一行是否恰为一条 #include "..."（引号包含），是则取出文件名。
// 只认整行的引号包含指令，因此不会误伤条件里的 __has_include("...") 或注释里的文本。
bool parseQuotedInclude(const std::string& text, size_t from, size_t to, std::string& name) {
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
  if (i >= to || text[i] != '"') return false;
  ++i;
  const size_t begin = i;
  while (i < to && text[i] != '"') ++i;
  if (i >= to) return false;  // 没有闭合引号
  name = text.substr(begin, i - begin);
  ++i;
  while (i < to && (isBlankChar(text[i]) || text[i] == '\r')) ++i;
  return i == to || text[i] == '\n';
}

class Concat {
 public:
  explicit Concat(const RenderInput& in) : in_(in) {
    for (const IncludeRecord& rec : *in_.includes) by_fid_[rec.fid].push_back(&rec);
    for (auto& entry : by_fid_)
      std::stable_sort(entry.second.begin(), entry.second.end(),
                       [](const IncludeRecord* a, const IncludeRecord* b) {
                         return a->offset < b->offset;
                       });
    // 被预处理跳过的字节区间（非激活分支等）：用来判断某个残留的 include 行
    // 是否位于非激活区域，只有这些行才需要在拼接时补内联。
    if (in_.masks != nullptr) {
      for (const MaskRange& m : *in_.masks) mask_by_fid_[m.fid].push_back({m.begin, m.end});
    }
  }

  std::string run() {
    const FileID main_fid = in_.sm->getMainFileID();
    if (main_fid.isInvalid()) return std::string();
    std::string path;
    if (auto entry = in_.sm->getFileEntryRefForID(main_fid)) path = normalizePath(entry->getName().str());
    std::string out = expand(Recorder::hashOf(main_fid), path, 0);
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    if (!out.empty()) out.push_back('\n');
    return out;
  }

 private:
  std::string expand(unsigned fid, const std::string& path, int depth) {
    if (depth > 64) return std::string();
    const std::string* text = nullptr;
    if (!path.empty()) {
      text = FileStore::instance().get(path);
      if (text == nullptr) text = FileStore::readDisk(path);
    }
    if (text == nullptr) return std::string();
    const auto it = by_fid_.find(fid);
    const std::vector<const IncludeRecord*>* list = it == by_fid_.end() ? nullptr : &it->second;
    std::string out;
    size_t pos = 0;
    if (list != nullptr) {
      for (const IncludeRecord* rec : *list) {
        const size_t at = rec->offset;
        if (at >= text->size()) continue;
        const size_t line_begin = text->rfind('\n', at);
        const size_t begin = line_begin == std::string::npos ? 0 : line_begin + 1;
        size_t end = text->find('\n', at);
        end = end == std::string::npos ? text->size() : end + 1;
        if (begin < pos) continue;
        appendSegment(out, fid, *text, pos, begin, path, depth);
        bool replaced = false;
        // 被打开文件的路径：首次内联时取 child_path，被预处理器跳过时 child_path 为空，
        // 退回 include 指令解析出的 target。两种来源都是同一份文件的规范化路径。
        const std::string child_path = !rec->child_path.empty() ? rec->child_path : rec->target;
        if (rec->keep) {
          // 系统头：原样保留 include 指令，交给目标编译器解析。
          out.append(*text, begin, end - begin);
          replaced = true;
        } else if (rec->child_fid == 0) {
          // 预处理器没有进入这个文件，说明它是被 #pragma once / 头文件守卫挡下的
          // 重复包含（无守卫头会再次进入，因此 child_fid 非 0）。此前已经内联过同一个
          // 受保护头时，这里不能再把原始 include 行补回来：否则输出里残留本地头引用，
          // 隔离目录编译会缺文件、原目录编译又会重定义。
          const bool guarded = !child_path.empty() && headerGuardOf(child_path).guarded();
          if (!(guarded && expanded_.count(child_path) > 0)) {
            // 判不清是「已内联的受保护头」时保守保留原样，行为与旧版一致。
            out.append(*text, begin, end - begin);
          }
          replaced = true;
        } else {
          const bool guarded = !child_path.empty() && headerGuardOf(child_path).guarded();
          if (guarded && expanded_.count(child_path) > 0) {
            replaced = true;  // 已经拼接过一次；有守卫时再包含一次是空的
          } else {
            const std::string child = expand(rec->child_fid, child_path, depth + 1);
            if (!child.empty()) {
              out += child;
              if (child.back() != '\n') out.push_back('\n');
            }
            if (guarded) expanded_.insert(child_path);
            replaced = true;
          }
        }
        (void)replaced;
        pos = end;
      }
    }
    appendSegment(out, fid, *text, pos, text->size(), path, depth);
    return stripPragmaOnce(std::move(out));
  }

  // 逐行复制 text[from, to)，但把落在「被预处理跳过的区间」（非激活分支）里、
  // 形如 #include "..." 的本地包含行替换成目标文件内容，保证 --keep-conditions
  // 仍能输出自包含单文件：该头此前从未被预处理器进入，没有 include 记录。
  void appendSegment(std::string& out, unsigned fid, const std::string& text, size_t from,
                     size_t to, const std::string& path, int depth) {
    size_t pos = from;
    while (pos < to) {
      const size_t nl = text.find('\n', pos);
      const size_t line_end = (nl == std::string::npos || nl >= to) ? to : nl + 1;
      std::string name;
      if (inSkippedRange(fid, static_cast<unsigned>(pos)) &&
          parseQuotedInclude(text, pos, line_end, name)) {
        const std::string resolved = resolveQuotedInclude(path, name);
        if (inlineLocalHeader(out, resolved, depth + 1)) {
          pos = line_end;
          continue;
        }
      }
      out.append(text, pos, line_end - pos);
      pos = line_end;
    }
  }

  bool inSkippedRange(unsigned fid, unsigned offset) const {
    const auto it = mask_by_fid_.find(fid);
    if (it == mask_by_fid_.end()) return false;
    for (const auto& range : it->second)
      if (offset >= range.first && offset < range.second) return true;
    return false;
  }

  // 把 resolved 指向的本地头内联进 out。返回 true 表示该行已处理（内联或按守卫丢弃）；
  // false 表示文件读不到，调用方保留原始 include 行。
  bool inlineLocalHeader(std::string& out, const std::string& resolved, int depth) {
    if (depth > 64) return false;
    const std::string* text = FileStore::instance().get(resolved);
    if (text == nullptr) return false;
    const bool guarded = headerGuardOf(resolved).guarded();
    if (guarded && expanded_.count(resolved) > 0) return true;  // 已内联过，丢弃该行
    const std::string child = expandUnentered(resolved, *text, depth);
    if (!child.empty()) {
      out += child;
      if (child.back() != '\n') out.push_back('\n');
    }
    if (guarded) expanded_.insert(resolved);
    return true;
  }

  // 展开一个「预处理从未进入」的文件：它没有 include 记录，也没有掩码信息，
  // 因此把它里面所有引号形式的本地包含都按行内联，其余原文照抄，最后去掉 #pragma once。
  std::string expandUnentered(const std::string& path, const std::string& text, int depth) {
    std::string out;
    size_t pos = 0;
    while (pos < text.size()) {
      const size_t nl = text.find('\n', pos);
      const size_t line_end = nl == std::string::npos ? text.size() : nl + 1;
      std::string name;
      if (parseQuotedInclude(text, pos, line_end, name)) {
        const std::string resolved = resolveQuotedInclude(path, name);
        if (inlineLocalHeader(out, resolved, depth + 1)) {
          pos = line_end;
          continue;
        }
      }
      out.append(text, pos, line_end - pos);
      pos = line_end;
    }
    return stripPragmaOnce(std::move(out));
  }

  static std::string stripPragmaOnce(std::string text) {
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

  const RenderInput& in_;
  std::map<unsigned, std::vector<const IncludeRecord*>> by_fid_;
  std::map<unsigned, std::vector<std::pair<unsigned, unsigned>>> mask_by_fid_;
  std::set<std::string> expanded_;
};

}  // namespace

std::string renderConcatTranslationUnit(const RenderInput& in) {
  if (in.sm == nullptr || in.includes == nullptr) return std::string();
  Concat concat(in);
  return concat.run();
}

}  // namespace algocopy
