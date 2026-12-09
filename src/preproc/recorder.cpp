#include "preproc/recorder.h"

#include "driver/diagnostic.h"
#include "preproc/guards.h"
#include "vfs/filebytes.h"

#include <clang/Basic/FileEntry.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/Preprocessor.h>
#include <llvm/ADT/StringRef.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace algocopy {

using namespace clang;

namespace {

bool isBlank(char c) { return c == ' ' || c == 0x09; }

// 收集形似标识符的 token，跳过注释与字面量，
// 这样不用写完整词法分析器也能检查 #if 条件。
void identWords(llvm::StringRef text, std::vector<std::string>& out) {
  const size_t n = text.size();
  size_t i = 0;
  while (i < n) {
    const char c = text[i];
    if (c == '/' && i + 1 < n && text[i + 1] == '/') {
      while (i < n && text[i] != 0x0A) ++i;
      continue;
    }
    if (c == '/' && i + 1 < n && text[i + 1] == '*') {
      i += 2;
      while (i + 1 < n && !(text[i] == '*' && text[i + 1] == '/')) ++i;
      i = i + 2 < n ? i + 2 : n;
      continue;
    }
    if (c == 0x22 || c == 0x27) {
      const char quote = c;
      ++i;
      while (i < n && text[i] != quote) {
        if (text[i] == 0x5C) ++i;
        ++i;
      }
      if (i < n) ++i;
      continue;
    }
    const bool start = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    if (!start) { ++i; continue; }
    const size_t begin = i;
    while (i < n) {
      const char d = text[i];
      const bool cont = (d >= 'a' && d <= 'z') || (d >= 'A' && d <= 'Z') ||
                        (d >= '0' && d <= '9') || d == '_';
      if (!cont) break;
      ++i;
    }
    out.push_back(text.substr(begin, i - begin).str());
  }
}
}  // namespace

Recorder::Recorder(SourceManager& sm) : sm_(sm) {}

const std::string& Recorder::pathOfFid(FileID fid) const {
  static const std::string kEmpty;
  const unsigned key = hashOf(fid);
  const auto hit = path_cache_.find(key);
  if (hit != path_cache_.end()) return hit->second;
  std::string path;
  if (const auto entry = sm_.getFileEntryRefForID(fid))
    path = normalizePath(std::string(entry->getName()));
  return path_cache_.emplace(key, std::move(path)).first->second;
}

std::string Recorder::lineText(FileID fid, unsigned offset) const {
  const std::string& path = pathOfFid(fid);
  if (path.empty()) return std::string();
  const std::string* text = FileStore::instance().get(path);
  if (!text) return std::string();
  const std::string& src = *text;
  unsigned begin = offset < src.size() ? offset : static_cast<unsigned>(src.size());
  while (begin > 0 && src[begin - 1] != 0x0A) --begin;
  unsigned end = begin;
  unsigned i = begin;
  while (i < src.size()) {
    if (src[i] == 0x0A) {
      // 紧挨在换行之前的反斜杠表示该指令的续行；CRLF 中反斜杠在 CR 之前，
      // 所以要先跳过 CR 再看前一个字节，否则续行判断永远不成立，宏体会被截断。
      unsigned before = i;
      if (before > begin && src[before - 1] == 0x0D) --before;
      if (before > begin && src[before - 1] == 0x5C) {
        end = i + 1;
        i = i + 1;
        continue;
      }
      break;
    }
    ++i;
  }
  if (end < i) end = i;
  std::string out = src.substr(begin, end - begin);
  while (!out.empty() && (out.back() == 0x0A || out.back() == 0x0D || isBlank(out.back()))) out.pop_back();
  return out;
}

void Recorder::FileChanged(SourceLocation loc, FileChangeReason reason,
                           SrcMgr::CharacteristicKind file_type, FileID prev_fid) {
  (void)prev_fid;
  if (reason != EnterFile) return;
  // 这是把条件编译相关的警告限定在用户自己的文件上所必需的。
  if (file_type == SrcMgr::C_User && loc.isValid())
    user_files_.insert(hashOf(sm_.getFileID(sm_.getExpansionLoc(loc))));
  if (!loc.isValid()) return;
  const FileID fid = sm_.getFileID(sm_.getExpansionLoc(loc));
  if (fid.isInvalid()) return;
  const unsigned hash = hashOf(fid);
  if (enter_order_.find(hash) == enter_order_.end()) enter_order_[hash] = order_++;
  if (std::getenv("AC_DEBUG")) {
    std::string name = "<none>";
    if (const auto entry = sm_.getFileEntryRefForID(fid)) name = normalizePath(std::string(entry->getName()));
    std::fprintf(stderr, "[rec] enter fid=%u name=%s" "\n", hash, name.c_str());
  }
  file_ids_.push_back(fid);
}

void Recorder::InclusionDirective(SourceLocation hash_loc, const Token& include,
                                  StringRef file_name, bool is_angled,
                                  CharSourceRange name_range, OptionalFileEntryRef file,
                                  StringRef search_path, StringRef relative_path,
                                  const Module* imported, bool module_imported,
                                  SrcMgr::CharacteristicKind kind) {
  (void)include;
  (void)file_name;
  (void)is_angled;
  (void)name_range;
  (void)search_path;
  (void)relative_path;
  (void)imported;
  (void)module_imported;
  if (hash_loc.isInvalid()) return;
  const SourceLocation loc = sm_.getExpansionLoc(hash_loc);
  const FileID fid = sm_.getFileID(loc);
  if (fid.isInvalid()) return;
  IncludeRecord rec;
  rec.fid = hashOf(fid);
  // 被打开文件的 getIncludeLoc() 指向文件名那个 token，所以
  // 指令这边也用同一个偏移量作键，让两端对得上。
  const SourceLocation name_loc = sm_.getExpansionLoc(name_range.getBegin());
  rec.offset = sm_.getFileID(name_loc) == fid ? sm_.getFileOffset(name_loc) : sm_.getFileOffset(loc);
  rec.order = order_++;
  rec.system = kind != SrcMgr::C_User;
  rec.from_system = sm_.isInSystemHeader(hash_loc);
  rec.keep = rec.system;
  rec.text = lineText(fid, rec.offset);
  const PresumedLoc presumed = sm_.getPresumedLoc(name_loc);
  if (presumed.isValid()) {
    rec.line = presumed.getLine();
    rec.column = presumed.getColumn();
  }
  if (file) rec.target = normalizePath(std::string(file->getName()));
  includes_.push_back(rec);
}

void Recorder::PragmaDirective(SourceLocation loc, PragmaIntroducerKind introducer) {
  (void)introducer;
  if (loc.isInvalid()) return;
  const SourceLocation exp = sm_.getExpansionLoc(loc);
  if (exp.isInvalid()) return;
  if (sm_.isInSystemHeader(exp) || sm_.isWrittenInScratchSpace(exp)) return;
  const FileID fid = sm_.getFileID(exp);
  if (fid.isInvalid()) return;
  PragmaRecord rec;
  rec.fid = hashOf(fid);
  rec.offset = sm_.getFileOffset(exp);
  rec.order = order_++;
  rec.text = lineText(fid, rec.offset);
  // pragma 名（once / GCC / message / pack …）：跳过 '#' 与 'pragma' 之后的第一个词。
  const std::string& t = rec.text;
  size_t i = t.find("pragma");
  if (i != std::string::npos) {
    i += 6;
    while (i < t.size() && (t[i] == ' ' || t[i] == 0x09)) ++i;
    const size_t b = i;
    while (i < t.size() && ((t[i] >= 'a' && t[i] <= 'z') || (t[i] >= 'A' && t[i] <= 'Z') ||
                            (t[i] >= '0' && t[i] <= '9') || t[i] == '_'))
      ++i;
    rec.name = t.substr(b, i - b);
  }
  pragmas_.push_back(rec);
}

void Recorder::MacroDefined(const Token& name, const MacroDirective* md) {
  (void)name;
  if (!md) return;
  const SourceLocation loc = sm_.getExpansionLoc(md->getLocation());
  if (!loc.isValid()) return;
  if (sm_.isInSystemHeader(loc) || sm_.isWrittenInScratchSpace(loc)) return;
  const FileID fid = sm_.getFileID(loc);
  if (fid.isInvalid()) return;
  // 用户自己代码定义的宏，绝不会是编译器预定义的宏。
  if (name.getIdentifierInfo() != nullptr)
    source_macros_.insert(name.getIdentifierInfo()->getName().str());
  MacroRecord rec;
  rec.fid = hashOf(fid);
  rec.offset = sm_.getFileOffset(loc);
  rec.order = order_++;
  rec.text = lineText(fid, rec.offset);
  rec.name = std::string(name.getIdentifierInfo() ? name.getIdentifierInfo()->getName() : "");
  if (const MacroInfo* info = md->getMacroInfo()) rec.empty = info->getNumTokens() == 0;
  rec.path = pathOfFid(fid);
  macros_.push_back(rec);
}

void Recorder::MacroUndefined(const Token& name, const MacroDefinition& md,
                              const MacroDirective* undef) {
  (void)name;
  (void)md;
  if (!undef) return;
  const SourceLocation loc = sm_.getExpansionLoc(undef->getLocation());
  if (!loc.isValid()) return;
  if (sm_.isInSystemHeader(loc) || sm_.isWrittenInScratchSpace(loc)) return;
  const FileID fid = sm_.getFileID(loc);
  if (fid.isInvalid()) return;
  // 用户自己代码定义的宏，绝不会是编译器预定义的宏。
  if (name.getIdentifierInfo() != nullptr)
    source_macros_.insert(name.getIdentifierInfo()->getName().str());
  MacroRecord rec;
  rec.undef = true;
  rec.fid = hashOf(fid);
  rec.offset = sm_.getFileOffset(loc);
  rec.order = order_++;
  rec.text = lineText(fid, rec.offset);
  rec.name = std::string(name.getIdentifierInfo() ? name.getIdentifierInfo()->getName() : "");
  rec.path = pathOfFid(fid);
  macros_.push_back(rec);
}

namespace {

unsigned lineBegin(const llvm::StringRef buf, unsigned off) {
  unsigned b = off;
  while (b > 0 && buf[b - 1] != '\n') --b;
  return b;
}

unsigned lineEnd(const llvm::StringRef buf, unsigned off) {
  unsigned e = off;
  while (e < buf.size() && buf[e] != '\n') ++e;
  if (e < buf.size()) ++e;
  return e;
}

}  // namespace

void Recorder::checkName(SourceLocation loc, llvm::StringRef name) {
  if (pp_ == nullptr || name.empty()) return;
  const IdentifierInfo* ii = pp_->getIdentifierInfo(name);
  if (ii == nullptr) return;
  const MacroInfo* mi = pp_->getMacroInfo(ii);
  // 用户通过 #define/-D/-U 控制的宏名属于用户自己的事；
  // 其他名字要么来自编译器，要么是它为别的平台会定义的保留名。
  if (source_macros_.find(name.str()) != source_macros_.end()) return;
  if (std::find(assumed_.begin(), assumed_.end(), name.str()) != assumed_.end()) return;
  const bool reserved = name.starts_with("__") ||
                        (name.size() > 1 && name[0] == '_' && name[1] >= 'A' && name[1] <= 'Z');
  if (mi == nullptr) {
    if (!reserved) return;
  } else if (!mi->isBuiltinMacro() && !reserved) {
    return;
  }
  const PresumedLoc ploc = sm_.getPresumedLoc(sm_.getExpansionLoc(loc));
  if (!ploc.isValid()) return;
  if (user_files_.find(hashOf(ploc.getFileID())) == user_files_.end()) return;
  const std::string key = std::string(name) + "@" + std::to_string(hashOf(ploc.getFileID())) +
                          ":" + std::to_string(ploc.getLine());
  if (!warned_.insert(key).second) return;
  // 几条就够了，足以把用户引到出问题的地方。
  if (warnings_.size() >= 8) return;
  std::string path;
  if (const auto entry = sm_.getFileEntryRefForID(ploc.getFileID()))
    path = normalizePath(std::string(entry->getName()));
  std::string msg = formatLocation(path, ploc.getLine(), ploc.getColumn());
  if (mi == nullptr) {
    msg += ": warning: condition tests '" + name.str() +
           "', which this platform does not define; the judge may define it differently";
  } else {
    msg += ": warning: condition depends on '" + name.str() +
           "' from the compiler's own macro set; the judge may define it differently";
  }
  msg += " (pass -D/-U to match it, or use --keep-conditions)";
  warnings_.push_back(msg);
}
void Recorder::checkCondition(SourceLocation loc, SourceRange cond) {
  if (pp_ == nullptr || loc.isInvalid() || !cond.isValid()) return;
  const SourceLocation begin = sm_.getExpansionLoc(loc);
  if (begin.isInvalid() || sm_.isInSystemHeader(begin)) return;
  bool invalid = false;
  const llvm::StringRef text =
      Lexer::getSourceText(CharSourceRange::getTokenRange(cond), sm_, LangOptions(), &invalid);
  if (invalid || text.empty()) return;
  std::vector<std::string> names;
  identWords(text, names);
  for (const std::string& nm : names) checkName(begin, nm);
}

void Recorder::maskDirective(clang::SourceLocation loc) {
  if (loc.isInvalid()) return;
  const clang::SourceLocation begin = sm_.getExpansionLoc(loc);
  if (begin.isInvalid()) return;
  const clang::FileID fid = sm_.getFileID(begin);
  if (fid.isInvalid()) return;
  const llvm::StringRef buf = sm_.getBufferOrFake(fid).getBuffer();
  const unsigned off = sm_.getFileOffset(begin);
  if (off > buf.size()) return;
  MaskRange r;
  r.fid = hashOf(fid);
  r.begin = lineBegin(buf, off);
  r.end = lineEnd(buf, off);
  masks_.push_back(r);
}

void Recorder::maskSpan(clang::SourceLocation begin_loc, clang::SourceLocation end_loc) {
  if (begin_loc.isInvalid()) return;
  const clang::SourceLocation begin = sm_.getExpansionLoc(begin_loc);
  const clang::FileID fid = sm_.getFileID(begin);
  if (fid.isInvalid()) return;
  const llvm::StringRef buf = sm_.getBufferOrFake(fid).getBuffer();
  const unsigned start = lineBegin(buf, sm_.getFileOffset(begin));
  unsigned stop = buf.size();
  if (end_loc.isValid()) {
    const clang::SourceLocation end = sm_.getExpansionLoc(end_loc);
    if (sm_.getFileID(end) == fid) stop = lineEnd(buf, sm_.getFileOffset(end));
  }
  if (stop <= start) return;
  MaskRange r;
  r.fid = hashOf(fid);
  r.begin = start;
  r.end = stop;
  masks_.push_back(r);
}

void Recorder::If(clang::SourceLocation loc, clang::SourceRange cond,
                  ConditionValueKind) {
  checkCondition(loc, cond);
  maskDirective(loc);
}
void Recorder::Elif(clang::SourceLocation loc, clang::SourceRange cond,
                    ConditionValueKind, clang::SourceLocation) {
  checkCondition(loc, cond);
  maskDirective(loc);
}
void Recorder::Ifdef(clang::SourceLocation loc, const clang::Token& name,
                     const clang::MacroDefinition&) {
  if (name.getIdentifierInfo() != nullptr) checkName(loc, name.getIdentifierInfo()->getName());
  maskDirective(loc);
}
void Recorder::Ifndef(clang::SourceLocation loc, const clang::Token& name,
                      const clang::MacroDefinition&) {
  if (name.getIdentifierInfo() != nullptr) checkName(loc, name.getIdentifierInfo()->getName());
  maskDirective(loc);
}
void Recorder::Elifdef(clang::SourceLocation loc, const clang::Token& name,
                       const clang::MacroDefinition&) {
  if (name.getIdentifierInfo() != nullptr) checkName(loc, name.getIdentifierInfo()->getName());
  maskDirective(loc);
}
void Recorder::Elifdef(clang::SourceLocation loc, clang::SourceRange cond,
                       clang::SourceLocation) {
  checkCondition(loc, cond);
  maskDirective(loc);
}
void Recorder::Elifndef(clang::SourceLocation loc, const clang::Token& name,
                        const clang::MacroDefinition&) {
  if (name.getIdentifierInfo() != nullptr) checkName(loc, name.getIdentifierInfo()->getName());
  maskDirective(loc);
}
void Recorder::Elifndef(clang::SourceLocation loc, clang::SourceRange cond,
                        clang::SourceLocation) {
  checkCondition(loc, cond);
  maskDirective(loc);
}
void Recorder::Else(clang::SourceLocation loc, clang::SourceLocation) { maskDirective(loc); }
void Recorder::Endif(clang::SourceLocation loc, clang::SourceLocation) { maskDirective(loc); }

void Recorder::SourceRangeSkipped(clang::SourceRange range, clang::SourceLocation) {
  maskSpan(range.getBegin(), range.getEnd());
}
void Recorder::finalize() {
  // FileChanged 只报告新进入的文件，父链接要从 source manager 反查回来：
  // getIncludeLoc(child) 就是打开该子文件的那条指令。
  // 逐文件线性扫全部 include 记录是 O(文件数 × include 数)；这里先按
  // (父 fid, 指令偏移) 建一张索引，同一位置的多条记录按原有顺序保留，
  // 匹配时仍取第一条（与旧行为一致：重复 include 指令各自绑各自的子文件）。
  std::map<std::pair<unsigned, unsigned>, std::vector<size_t>> by_site;
  for (size_t i = 0; i < includes_.size(); ++i) {
    const IncludeRecord& r = includes_[i];
    if (r.child_fid != 0) continue;
    by_site[{r.fid, r.offset}].push_back(i);
  }
  std::map<std::pair<unsigned, unsigned>, size_t> consumed;
  for (const FileID fid : file_ids_) {
    const SourceLocation inc = sm_.getIncludeLoc(fid);
    if (std::getenv("AC_DEBUG"))
      std::fprintf(stderr, "[fin] fid=%u inclocvalid=%d" "\n", hashOf(fid), inc.isValid() ? 1 : 0);
    if (inc.isInvalid()) continue;
    const SourceLocation exp = sm_.getExpansionLoc(inc);
    const FileID parent = sm_.getFileID(exp);
    if (parent.isInvalid()) continue;
    const auto key = std::make_pair(hashOf(parent), sm_.getFileOffset(exp));
    if (std::getenv("AC_DEBUG"))
      std::fprintf(stderr, "[fin] child=%u parent=%u off=%u" "\n", hashOf(fid), key.first,
                   key.second);
    const auto slot = by_site.find(key);
    if (slot == by_site.end()) continue;
    size_t& next = consumed[key];
    if (next >= slot->second.size()) continue;
    IncludeRecord& r = includes_[slot->second[next++]];
    r.child_fid = hashOf(fid);
    r.child_path = pathOfFid(fid);
  }
  detectCycles();
}

void Recorder::detectCycles() {
  std::map<unsigned, std::string> paths;
  for (const FileID fid : file_ids_) {
    const std::string& path = pathOfFid(fid);
    if (!path.empty()) paths[hashOf(fid)] = path;
  }
  std::map<unsigned, unsigned> parent;
  for (const IncludeRecord& r : includes_) {
    if (r.child_fid != 0) parent[r.child_fid] = r.fid;
  }
  std::set<std::string> reported;
  for (const IncludeRecord& r : includes_) {
    if (r.child_fid == 0) continue;
    const std::string target = r.child_path.empty() ? paths[r.child_fid] : r.child_path;
    if (target.empty()) continue;
    // 带守卫的头文件自己就会终止递归；这种包含环是合法的。
    if (headerGuardOf(target).guarded()) continue;
    std::vector<unsigned> chain;
    unsigned cur = r.fid;
    bool found = false;
    while (true) {
      chain.push_back(cur);
      const auto it = parent.find(cur);
      if (it == parent.end()) break;
      cur = it->second;
      if (paths[cur] == target) {
        found = true;
        break;
      }
      if (chain.size() > 512) break;
    }
    if (!found) continue;
    std::string arrow;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      if (!arrow.empty()) arrow += " -> ";
      arrow += paths[*it];
    }
    arrow += " -> " + target;
    if (!reported.insert(arrow).second) continue;
    if (errors_.size() >= 40) continue;
    errors_.push_back(target + ":" + std::to_string(r.line) + ":" + std::to_string(r.column) +
                      ": error: include cycle detected (unbounded expansion): " + arrow);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      if (paths[*it].empty()) continue;
      errors_.push_back("  in file included from " + paths[*it]);
    }
    errors_.push_back("  in file included from " + target);
  }
}

}  // namespace algocopy
