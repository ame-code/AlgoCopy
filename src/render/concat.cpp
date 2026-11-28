#include "render/render.h"

#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "preproc/guards.h"
#include "vfs/filebytes.h"

namespace algocopy {
namespace {

using namespace clang;

// True for a line that only contains a #pragma once directive.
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

class Concat {
 public:
  explicit Concat(const RenderInput& in) : in_(in) {
    for (const IncludeRecord& rec : *in_.includes) by_fid_[rec.fid].push_back(&rec);
    for (auto& entry : by_fid_)
      std::stable_sort(entry.second.begin(), entry.second.end(),
                       [](const IncludeRecord* a, const IncludeRecord* b) {
                         return a->offset < b->offset;
                       });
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
        out.append(*text, pos, begin - pos);
        bool replaced = false;
        if (rec->keep || rec->child_fid == 0) {
          out.append(*text, begin, end - begin);
          replaced = true;
        } else {
          const std::string child_path = !rec->child_path.empty() ? rec->child_path : rec->target;
          const bool guarded = !child_path.empty() && headerGuardOf(child_path).guarded();
          if (guarded && expanded_.count(child_path) > 0) {
            replaced = true;  // already spliced once; the guard makes the repeat empty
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
    out.append(*text, pos, text->size() - pos);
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
  std::set<std::string> expanded_;
};

}  // namespace

std::string renderConcatTranslationUnit(const RenderInput& in) {
  if (in.sm == nullptr || in.includes == nullptr) return std::string();
  Concat concat(in);
  return concat.run();
}

}  // namespace algocopy
