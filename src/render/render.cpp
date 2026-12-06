#include "render/render.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <llvm/ADT/StringRef.h>

#include "analysis/family.h"
#include "preproc/guards.h"
#include "vfs/filebytes.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace algocopy {

using namespace clang;

namespace {

constexpr char kLF = static_cast<char>(0x0A);
constexpr char kTab = static_cast<char>(0x09);
constexpr char kSpace = static_cast<char>(0x20);

struct Piece {
  unsigned offset = 0;
  // 片段覆盖的源码区间 [offset, end)。只有声明片段才填，用于识别同一条语句被多个声明
  // 重复覆盖的情况（`typedef struct { ... } X;` 里的匿名 RecordDecl 与 TypedefDecl）。
  unsigned end = 0;
  unsigned child = 0;
  std::string text;
  bool block = false;  // 输出该片段之前保留一个空行
  // 系统 #include 行会置此字段：内容相同的重复项在输出时合并掉。
  std::string dedupe_key;
};


// 输出始终以 LF 结尾：片段保留其来源文件所用的换行符，否则 Windows CRT 会把
// CRLF 文件里的每个 LF 又变成 CRLF（每行后面多出一个空行）。
// 调用方可以以二进制模式写出结果。
std::string normalizeEol(std::string text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    if (ch == 0x0D) {
      if (i + 1 < text.size() && text[i + 1] == 0x0A) ++i;
      out.push_back(kLF);
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

bool isBlank(char c) { return c == kSpace || c == kTab || c == kLF || c == 0x0D; }

// 跳过空白与注释，返回下一个有效字符的偏移；到达末尾时返回 buf.size()。
unsigned skipTrivia(const llvm::StringRef buf, unsigned k) {
  while (k < buf.size()) {
    const char ch = buf[k];
    if (isBlank(ch)) {
      ++k;
      continue;
    }
    if (ch == '/' && k + 1 < buf.size() && buf[k + 1] == '/') {
      while (k < buf.size() && buf[k] != kLF) ++k;
      continue;
    }
    if (ch == '/' && k + 1 < buf.size() && buf[k + 1] == 0x2A) {
      k += 2;
      while (k + 1 < buf.size() && !(buf[k] == 0x2A && buf[k + 1] == '/')) ++k;
      k = std::min<unsigned>(k + 2, static_cast<unsigned>(buf.size()));
      continue;
    }
    break;
  }
  return k;
}

// 从 k 起扫描到同层的分号，返回分号之后的偏移。跨越字符串/字符字面量、注释与
// 圆括号/方括号/花括号的嵌套；找不到分号时返回末尾。用于把一条多声明符声明语句整段取出。
unsigned scanToSemicolon(const llvm::StringRef buf, unsigned k) {
  int depth = 0;
  while (k < buf.size()) {
    const char ch = buf[k];
    if (ch == '/' && k + 1 < buf.size() && buf[k + 1] == '/') {
      while (k < buf.size() && buf[k] != kLF) ++k;
      continue;
    }
    if (ch == '/' && k + 1 < buf.size() && buf[k + 1] == 0x2A) {
      k += 2;
      while (k + 1 < buf.size() && !(buf[k] == 0x2A && buf[k + 1] == '/')) ++k;
      k = std::min<unsigned>(k + 2, static_cast<unsigned>(buf.size()));
      continue;
    }
    if (ch == 34 || ch == 39) {
      const char quote = ch;
      ++k;
      while (k < buf.size() && buf[k] != quote) {
        if (buf[k] == 92) ++k;
        ++k;
      }
      ++k;
      continue;
    }
    if (ch == '(' || ch == '[' || ch == '{') {
      ++depth;
      ++k;
      continue;
    }
    if (ch == ')' || ch == ']' || ch == '}') {
      if (depth > 0) --depth;
      ++k;
      continue;
    }
    if (ch == ';' && depth == 0) return k + 1;
    ++k;
  }
  return static_cast<unsigned>(buf.size());
}

// 宏生成的声明（例如 DEF_SOLVER(alpha, 11)）在 AST 里的起止都落在宏体内部，按偏移切片
// 只能得到宏名本身。这里认出起点处的宏调用并返回它的结尾；起点不是「标识符 + 括号列表」
// 这种形状时原样返回。
unsigned macroInvocationEnd(const llvm::StringRef buf, unsigned begin_off) {
  const auto isIdent = [](char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
           ch == '_';
  };
  unsigned k = begin_off;
  if (k >= buf.size() || !isIdent(buf[k]) || (buf[k] >= '0' && buf[k] <= '9')) return begin_off;
  while (k < buf.size() && isIdent(buf[k])) ++k;
  unsigned p = skipTrivia(buf, k);
  if (p >= buf.size() || buf[p] != '(') return begin_off;
  int depth = 0;
  while (p < buf.size()) {
    const char ch = buf[p];
    if (ch == '/' && p + 1 < buf.size() && buf[p + 1] == '/') {
      while (p < buf.size() && buf[p] != kLF) ++p;
      continue;
    }
    if (ch == 34 || ch == 39) {
      const char quote = ch;
      ++p;
      while (p < buf.size() && buf[p] != quote) {
        if (buf[p] == 92) ++p;
        ++p;
      }
      ++p;
      continue;
    }
    if (ch == '(') {
      ++depth;
    } else if (ch == ')') {
      --depth;
      if (depth == 0) {
        // 宏调用自身的分号属于这条声明语句：`FOO(x);`。原文没写就停在这里。
        const unsigned tail = skipTrivia(buf, p + 1);
        if (tail < buf.size() && buf[tail] == 0x3B) return tail + 1;
        return p + 1;
      }
    }
    ++p;
  }
  return begin_off;
}

bool isPragmaLine(const std::string& text) {
  size_t i = 0;
  while (i < text.size() && (text[i] == kSpace || text[i] == kTab)) ++i;
  if (i >= text.size() || text[i] != 0x23) return false;
  ++i;
  while (i < text.size() && (text[i] == kSpace || text[i] == kTab)) ++i;
  return text.compare(i, 6, "pragma") == 0;
}

// 构造 [begin, end) 区间的文本，同时把被预处理丢弃的区域剔除。
// cuts 已按区间排序并合并：先二分到第一个可能相交的区间，再顺序拼接，
// 否则每个声明片段都要从整个文件的第一个掩码开始扫。
std::string sliceMasked(const llvm::StringRef buf, unsigned begin, unsigned end,
                        const std::vector<std::pair<unsigned, unsigned>>& cuts) {
  if (cuts.empty() || end <= begin) return buf.substr(begin, end - begin).str();
  std::string out;
  unsigned cursor = begin;
  const auto first = std::upper_bound(
      cuts.begin(), cuts.end(), cursor,
      [](unsigned value, const std::pair<unsigned, unsigned>& cut) {
        return value < cut.second;
      });
  for (auto it = first; it != cuts.end(); ++it) {
    const auto& cut = *it;
    if (cut.first >= end) break;
    if (cut.first > cursor) {
      const unsigned stop = std::min(cut.first, end);
      out.append(buf.data() + cursor, stop - cursor);
    }
    if (cut.second > cursor) cursor = std::min(cut.second, end);
    if (cursor >= end) break;
  }
  if (cursor < end) out.append(buf.data() + cursor, end - cursor);
  return out;
}

std::string trimRight(std::string s) {
  while (!s.empty() && isBlank(s.back())) s.pop_back();
  return s;
}

// 从表达式上下文里抠出来的声明（比如被当作参数类型使用的记录声明）
// 没有结尾分号；这里把它补上。
std::string finishDecl(std::string text) {
  text = trimRight(std::move(text));
  if (text.empty()) return text;
  const char last = text.back();
  if (last != 0x3B && last != 0x7D) text.push_back(0x3B);
  return text;
}

namespace {

bool isIdentStart(char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == 36;
}

bool isIdentChar(char ch) {
  return isIdentStart(ch) || (ch >= '0' && ch <= '9');
}

// 收集真正出现在代码里的标识符，跳过注释与字符串/字符字面量
// （它们的内容不会被当成宏展开）。
void scanIdents(const std::string& text, std::set<std::string>& out) {
  size_t i = 0;
  while (i < text.size()) {
    const char ch = text[i];
    if (ch == '/' && i + 1 < text.size() && text[i + 1] == '/') {
      while (i < text.size() && text[i] != kLF) ++i;
      continue;
    }
    if (ch == '/' && i + 1 < text.size() && text[i + 1] == '*') {
      i += 2;
      while (i + 1 < text.size() && !(text[i] == '*' && text[i + 1] == '/')) ++i;
      i = i + 2 < text.size() ? i + 2 : text.size();
      continue;
    }
    if (ch == 34 || ch == 39) {
      const char quote = ch;
      ++i;
      while (i < text.size() && text[i] != quote) {
        if (text[i] == 92) ++i;
        ++i;
      }
      ++i;
      continue;
    }
    if (isIdentStart(ch)) {
      const size_t begin = i;
      while (i < text.size() && isIdentChar(text[i])) ++i;
      out.insert(text.substr(begin, i - begin));
      continue;
    }
    ++i;
  }
}

}  // namespace

class Renderer {
 public:
  explicit Renderer(const RenderInput& in) : in_(in) {
    if (in_.fids != nullptr) {
      for (const FileID id : *in_.fids) {
        const unsigned hash = Recorder::hashOf(id);
        fid_ids_[hash] = id;
      }
    }
    if (in_.masks == nullptr) return;
    std::map<unsigned, std::vector<std::pair<unsigned, unsigned>>> raw;
    for (const MaskRange& m : *in_.masks) raw[m.fid].push_back({m.begin, m.end});
    for (auto& entry : raw) {
      auto& list = entry.second;
      std::sort(list.begin(), list.end());
      std::vector<std::pair<unsigned, unsigned>> merged;
      for (const auto& r : list) {
        if (!merged.empty() && r.first <= merged.back().second) {
          merged.back().second = std::max(merged.back().second, r.second);
        } else {
          merged.push_back(r);
        }
      }
      masks_[entry.first] = std::move(merged);
    }
  }

  std::string run();

 private:
  using Pieces = std::vector<Piece>;

  void addPiece(unsigned fid, const Piece& piece);
  void collect(DeclContext* dc);
  void collectUsings();
  bool isEmittable(const Decl* d) const;
  bool declText(const Decl* d, Piece& out,
                SourceLocation begin_override = SourceLocation()) const;
  bool containerBraces(const Decl* d, Piece& open, Piece& close) const;
  unsigned fidOf(SourceLocation loc) const;
  bool namespaceKept(const NamespaceDecl* ns) const;
  bool targetKept(const Decl* d) const;
  void emitFile(unsigned fid, std::string& out, int depth);
  // --line-directives：在片段前补一行 #line，让编译器的诊断指回原始文件。
  // 返回下一个输出行对应的源文件行号；无法定位或未开启时返回 0。
  unsigned emitLineDirective(std::string& out, unsigned fid, unsigned offset);
  std::string pathOfFid(unsigned fid);

  const RenderInput& in_;
  std::map<unsigned, std::vector<std::pair<unsigned, unsigned>>> masks_;
  std::map<unsigned, Pieces> pieces_;
  // 每个文件已出现片段区间的右端上界，用来跳过按偏移递增时的无谓扫描。
  std::map<unsigned, unsigned> max_interval_end_;
  std::set<std::string> emitted_system_;
  std::set<std::string> seen_;
  std::vector<std::pair<unsigned, const Decl*>> usings_;
  std::set<std::string> expanded_;
  // --line-directives 的状态：哈希到 FileID/路径的映射，以及上一条 #line 建立起来
  // 的「文件 + 下一行行号」，用于跳过连续片段之间不必要的重复指令。
  std::map<unsigned, clang::FileID> fid_ids_;
  std::map<unsigned, std::string> fid_paths_;
  // --line-directives 的行号查找：每个文件一份换行偏移表，按偏移二分。
  std::map<unsigned, std::vector<unsigned>> line_index_;
  unsigned line_fid_ = 0;
  unsigned line_next_ = 0;
};

void Renderer::addPiece(unsigned fid, const Piece& piece) {
  Pieces& list = pieces_[fid];
  // 一条声明语句可能被多个声明各自覆盖一段：`typedef struct { ... } X;` 里的匿名
  // RecordDecl 与 TypedefDecl 起点不同、终点却是同一个分号，各自切出一段互相重叠的
  // 文本，原样输出等于把同一条语句写两遍（`<unnamed struct> X` 重复定义直接编译报错）。
  // 所以只保留覆盖面更大的那一段：被已有片段完全包住的新片段丢弃，反过来则替换掉被
  // 包住的旧片段。花括号片段与 #include 片段不带区间，不参与这项比较。
  if (piece.child == 0 && piece.end > piece.offset) {
    unsigned& max_end = max_interval_end_[fid];
    // 常见情形是声明按源文件偏移递增地到来：新片段整体落在所有既有区间之后，
    // 既不可能被包住、也不可能包住别人，直接跳过下面的线性扫描。
    // max_end 只增不减（被包住的旧片段删除后也不回填），因此它始终是上界，判定依然保守。
    if (piece.offset < max_end) {
      bool skip = false;
      for (auto it = list.begin(); it != list.end();) {
        if (it->child != 0 || it->end <= it->offset) {
          ++it;
          continue;
        }
        if (it->offset <= piece.offset && piece.end <= it->end) {
          skip = true;
          break;
        }
        if (piece.offset <= it->offset && it->end <= piece.end) {
          it = list.erase(it);
          continue;
        }
        ++it;
      }
      if (skip) return;
    }
    max_end = std::max(max_end, piece.end);
  }
  list.push_back(piece);
}

unsigned Renderer::fidOf(SourceLocation loc) const {
  const SourceLocation exp = in_.sm->getExpansionLoc(loc);
  if (exp.isInvalid()) return 0;
  const FileID fid = in_.sm->getFileID(exp);
  return fid.isInvalid() ? 0 : Recorder::hashOf(fid);
}

std::string Renderer::pathOfFid(unsigned fid) {
  const auto hit = fid_paths_.find(fid);
  if (hit != fid_paths_.end()) return hit->second;
  std::string path;
  const auto id = fid_ids_.find(fid);
  if (id != fid_ids_.end()) {
    if (const auto entry = in_.sm->getFileEntryRefForID(id->second))
      path = normalizePath(std::string(entry->getName()));
  }
  fid_paths_[fid] = path;
  return path;
}

unsigned Renderer::emitLineDirective(std::string& out, unsigned fid, unsigned offset) {
  if (!in_.line_directives) return 0;
  const std::string path = pathOfFid(fid);
  if (path.empty()) return 0;
  const auto id = fid_ids_.find(fid);
  if (id == fid_ids_.end()) return 0;
  const StringRef buf = in_.sm->getBufferOrFake(id->second).getBuffer();
  if (offset > buf.size()) return 0;
  // 每个片段的行号都要从文件头数换行；缓存一份换行偏移表后改成二分。
  auto [slot, fresh] = line_index_.try_emplace(fid);
  std::vector<unsigned>& newlines = slot->second;
  if (fresh) {
    for (unsigned i = 0; i < buf.size(); ++i) {
      if (buf[i] == kLF) newlines.push_back(i);
    }
  }
  const unsigned line =
      1 + static_cast<unsigned>(std::lower_bound(newlines.begin(), newlines.end(), offset) -
                                newlines.begin());
  // 上一条 #line 已经建立了「这个文件的这一行」，连续片段之间不必重复。
  if (fid == line_fid_ && line == line_next_) return line;
  std::string escaped;
  for (const char ch : path) {
    if (ch == '"' || ch == 92) escaped.push_back(92);
    escaped.push_back(ch);
  }
  out += "#line ";
  out += std::to_string(line);
  out += " \"";
  out += escaped;
  out += "\"";
  out.push_back(kLF);
  line_fid_ = fid;
  line_next_ = 0;
  return line;
}

bool Renderer::isEmittable(const Decl* d) const {
  if (!d || d->isImplicit()) return false;
  const Decl* root = familyRoot(d);
  if (!root || !in_.valid->count(root)) return false;
  // 用户给库模板写的特化共享同一个（系统头里的）家族根，所以「家族根存活」不足以说明
  // 这个特化本身被用到：还要看它是否在保留名单里，否则同一个家族里没人用的特化会被
  // 顺带输出，并把它所适配的类型一起留在结果里。
  if (in_.pendingSpecializations != nullptr &&
      in_.pendingSpecializations->count(d->getCanonicalDecl()) != 0) {
    if (in_.keptSpecializations == nullptr ||
        in_.keptSpecializations->count(d->getCanonicalDecl()) == 0)
      return false;
  }
  const SourceLocation loc = in_.sm->getExpansionLoc(d->getBeginLoc());
  if (loc.isInvalid()) return false;
  if (in_.sm->isInSystemHeader(loc) || in_.sm->isWrittenInScratchSpace(loc)) return false;
  return true;
}

bool Renderer::declText(const Decl* d, Piece& out, SourceLocation begin_override) const {
  const SourceManager& sm = *in_.sm;
  const SourceLocation begin =
      sm.getExpansionLoc(begin_override.isValid() ? begin_override : d->getBeginLoc());
  const SourceLocation end = sm.getExpansionLoc(d->getEndLoc());
  if (begin.isInvalid() || end.isInvalid()) return false;
  const FileID fid = sm.getFileID(begin);
  if (fid != sm.getFileID(end)) return false;
  const StringRef buf = sm.getBufferOrFake(fid).getBuffer();
  const unsigned off = sm.getFileOffset(begin);
  const SourceLocation token_end =
      Lexer::getLocForEndOfToken(end, 0, sm, in_.ctx->getLangOpts());
  unsigned end_off = token_end.isValid() ? sm.getFileOffset(token_end)
                                         : sm.getFileOffset(end) + 1;
  if (end_off > buf.size()) end_off = static_cast<unsigned>(buf.size());
  // 声明可能由宏展开产生：此时 AST 的起止偏移都落在宏体内部，按偏移切片只会得到宏名。
  // 只有起止位置确实来自宏展开时才这样处理，否则 `Box(const char*)` 这种正常声明会被误认。
  const bool from_macro = d->getBeginLoc().isMacroID() || d->getEndLoc().isMacroID();
  const unsigned macro_end = from_macro ? macroInvocationEnd(buf, off) : off;
  if (macro_end > off) {
    out.offset = off;
    out.end = macro_end;
    out.child = 0;
    const auto found = masks_.find(Recorder::hashOf(fid));
    const std::vector<std::pair<unsigned, unsigned>> no_cuts;
    const std::vector<std::pair<unsigned, unsigned>>& cuts =
        found == masks_.end() ? no_cuts : found->second;
    // 宏调用的文本原样保留：分号已由 macroInvocationEnd 一并取出，这里再补一个会重复。
    out.text = trimRight(sliceMasked(buf, off, macro_end, cuts));
    out.block = true;
    return true;
  }
  // 一条声明语句可以声明多个名字（`int head[M], ecnt;` 或 `struct Edge {...} e[M];`），
  // 而 AST 里每个名字各有自己的结束位置。只取到第一个名字会截断语句，所以扫到同层的分号。
  const unsigned decl_end = end_off;
  unsigned semi_end = end_off;
  const unsigned a = skipTrivia(buf, end_off);
  const bool at_end = a >= buf.size();
  if (!at_end && buf[a] == 0x3B) {
    semi_end = a + 1;
  } else if (!at_end) {
    const char next_ch = buf[a];
    const bool continues = next_ch == 0x2C || next_ch == 0x5B || next_ch == 0x28 || next_ch == 0x3D;
    // 推导指引的尾部返回类型：`Box(const char*) -> Box<std::string>;`。
    const bool arrow = next_ch == 0x2D && a + 1 < buf.size() && buf[a + 1] == 0x3E;
    // 类型定义后面还可以紧跟声明符：`struct Edge {...} e[M];`。此时 AST 里记录的结束位置在
    // 右花括号上，紧随其后的标识符/指针符号都属于同一条语句。
    // 只有「类型定义 + 声明符」这一形态才这样补：`const struct Circle& c` 里的
    // elaborated-type-specifier 不是定义，其后的 `&` 属于外层声明，不能继续扫描。
    const auto* as_tag = dyn_cast<TagDecl>(d);
    const bool tagged = as_tag != nullptr && as_tag->isCompleteDefinition() &&
                        (isIdentChar(next_ch) || next_ch == 0x2A || next_ch == 0x26);
    if (continues || arrow || tagged) semi_end = scanToSemicolon(buf, decl_end);
  }
  if (semi_end > end_off) end_off = semi_end;
  if (end_off <= off) return false;
  out.offset = off;
  out.end = end_off;
  out.child = 0;
  const auto found = masks_.find(Recorder::hashOf(fid));
  const std::vector<std::pair<unsigned, unsigned>> no_cuts;
  const std::vector<std::pair<unsigned, unsigned>>& cuts =
      found == masks_.end() ? no_cuts : found->second;
  out.text = finishDecl(sliceMasked(buf, off, end_off, cuts));
  out.block = true;
  return true;
}

bool Renderer::containerBraces(const Decl* d, Piece& open, Piece& close) const {
  const SourceManager& sm = *in_.sm;
  const SourceLocation begin = sm.getExpansionLoc(d->getBeginLoc());
  const SourceLocation end = sm.getExpansionLoc(d->getEndLoc());
  if (begin.isInvalid() || end.isInvalid()) return false;
  const FileID fid = sm.getFileID(begin);
  if (fid != sm.getFileID(end)) return false;
  const StringRef buf = sm.getBufferOrFake(fid).getBuffer();
  const unsigned off = sm.getFileOffset(begin);
  const unsigned end_off = sm.getFileOffset(end);
  unsigned i = off;
  while (i < end_off && buf[i] != 0x7B) ++i;
  if (i >= end_off) return false;
  open.offset = off;
  open.child = 0;
  open.text = trimRight(buf.substr(off, i + 1 - off).str());
  open.block = false;
  close.offset = end_off;
  close.child = 0;
  close.text = "}";
  close.block = false;
  return true;
}

bool Renderer::namespaceKept(const NamespaceDecl* ns) const {
  if (!ns) return false;
  ns = ns->getCanonicalDecl();
  const SourceLocation loc = in_.sm->getExpansionLoc(ns->getBeginLoc());
  if (loc.isInvalid()) return false;
  // 系统命名空间由保留的 #include 提供，无需在输出片段中查找。
  if (in_.sm->isInSystemHeader(loc)) return true;
  const unsigned fid = fidOf(loc);
  const auto it = pieces_.find(fid);
  if (it == pieces_.end()) return false;
  const unsigned off = in_.sm->getFileOffset(loc);
  for (const Piece& piece : it->second) {
    if (piece.text.empty() || piece.text[0] == 0x7D) continue;
    if (piece.offset > off) return true;
  }
  return false;
}

bool Renderer::targetKept(const Decl* d) const {
  if (!d) return false;
  if (const auto* ns = dyn_cast<NamespaceDecl>(d)) return namespaceKept(ns);
  if (const auto* na = dyn_cast<NamespaceAliasDecl>(d)) return targetKept(na->getNamespace());
  return in_.valid->count(familyRoot(d)) != 0;
}

void Renderer::collect(DeclContext* dc) {
  for (Decl* d : dc->decls()) {
    if (!d) continue;
    if (auto* ns = dyn_cast<NamespaceDecl>(d)) {
      // 命名空间的开头部分按声明重新生成而不是照抄原文，
      // 因为 C++17 的嵌套命名空间写法（namespace a::b）与
      // inline namespace 会让源文本不可靠。
      const SourceLocation begin = in_.sm->getExpansionLoc(ns->getBeginLoc());
      const SourceLocation end = in_.sm->getExpansionLoc(ns->getEndLoc());
      if (begin.isInvalid() || end.isInvalid()) continue;
      const unsigned fid = fidOf(ns->getBeginLoc());
      if (fid == 0) continue;
      const size_t mark = pieces_[fid].size();
      collect(ns);
      if (pieces_[fid].size() == mark) continue;
      Piece open;
      open.offset = in_.sm->getFileOffset(begin);
      open.child = 0;
      open.block = false;
      if (ns->isAnonymousNamespace()) {
        open.text = "namespace {";
      } else {
        open.text = ns->isInline() ? "inline namespace " : "namespace ";
        open.text += ns->getNameAsString();
        open.text += " {";
      }
      Piece close;
      close.offset = in_.sm->getFileOffset(end);
      close.child = 0;
      close.block = false;
      close.text = "}";
      addPiece(fid, open);
      addPiece(fid, close);
      continue;
    }
    if (auto* ls = dyn_cast<LinkageSpecDecl>(d)) {
      if (!ls->hasBraces()) {
        if (isEmittable(d)) {
          Piece piece;
          if (declText(d, piece)) addPiece(fidOf(d->getBeginLoc()), piece);
        }
        continue;
      }
      const SourceLocation begin = in_.sm->getExpansionLoc(ls->getBeginLoc());
      const SourceLocation end = in_.sm->getExpansionLoc(ls->getEndLoc());
      if (begin.isInvalid() || end.isInvalid()) continue;
      const unsigned fid = fidOf(ls->getBeginLoc());
      if (fid == 0) continue;
      const size_t mark = pieces_[fid].size();
      collect(ls);
      if (pieces_[fid].size() == mark) continue;
      Piece open;
      open.offset = in_.sm->getFileOffset(begin);
      open.child = 0;
      open.block = false;
      open.text = ls->getLanguage() == LinkageSpecLanguageIDs::C ? "extern \"C\" {" : "extern \"C++\" {";
      Piece close;
      close.offset = in_.sm->getFileOffset(end);
      close.child = 0;
      close.block = false;
      close.text = "}";
      addPiece(fid, open);
      addPiece(fid, close);
      continue;
    }
    if (isa<UsingDirectiveDecl>(d) || isa<UsingDecl>(d) || isa<NamespaceAliasDecl>(d)) {
      usings_.emplace_back(fidOf(d->getBeginLoc()), d);
      continue;
    }
    if (!isEmittable(d)) continue;
    Piece piece;
    if (!declText(d, piece, templateKeywordOf(d))) continue;
    const unsigned fid = fidOf(d->getBeginLoc());
    if (fid == 0) continue;
    const std::string key = std::to_string(fid) + ":" + std::to_string(piece.offset);
    if (!seen_.insert(key).second) continue;
    addPiece(fid, piece);
  }
}

void Renderer::collectUsings() {
  for (const auto& entry : usings_) {
    const unsigned fid = entry.first;
    const Decl* d = entry.second;
    if (fid == 0) continue;
    bool keep = false;
    if (const auto* ud = dyn_cast<UsingDirectiveDecl>(d)) {
      keep = targetKept(ud->getNominatedNamespace());
    } else if (const auto* u = dyn_cast<UsingDecl>(d)) {
      for (const UsingShadowDecl* shadow : u->shadows()) {
        if (targetKept(shadow->getTargetDecl())) { keep = true; break; }
      }
    } else if (const auto* na = dyn_cast<NamespaceAliasDecl>(d)) {
      keep = targetKept(na->getNamespace());
    }
    if (!keep) continue;
    Piece piece;
    if (!declText(d, piece)) continue;
    addPiece(fid, piece);
  }
}

void Renderer::emitFile(unsigned fid, std::string& out, int depth) {
  if (depth > 256) return;
  const auto it = pieces_.find(fid);
  if (it == pieces_.end()) return;
  Pieces& v = it->second;
  std::stable_sort(v.begin(), v.end(),
                   [](const Piece& a, const Piece& b) { return a.offset < b.offset; });
  // 容器的大括号本身就是一个片段，所以它的第一个成员不能带上
  // 用来分隔普通顶层声明的那个空行。
  bool after_open = false;
  for (const Piece& piece : v) {
    if (!piece.dedupe_key.empty() && !emitted_system_.insert(piece.dedupe_key).second) continue;
    if (piece.child != 0) {
      emitFile(piece.child, out, depth + 1);
      after_open = false;
      continue;
    }
    if (piece.text.empty()) continue;
    if (!out.empty() && out.back() != kLF) out.push_back(kLF);
    if (piece.block && !out.empty() && !after_open) out.push_back(kLF);
    // 先补 #line，再把片段文本写出去；行号按片段自身的换行数往前推。
    if (const unsigned start_line = emitLineDirective(out, fid, piece.offset)) {
      // 片段的最后一行之后紧接着的那一行才是下一个输出片段的起点。
      line_next_ = start_line +
                   static_cast<unsigned>(std::count(piece.text.begin(), piece.text.end(), kLF)) + 1;
    }
    out += piece.text;
    out.push_back(kLF);
    after_open = piece.text.back() == 0x7B;
  }
}

namespace {

// 系统头是以一条普通 #include 行输出的，所以再来一条完全相同的行毫无贡献
// （该头自己带守卫）。<cassert> 是例外：改完 NDEBUG 之后重新包含它
// 是常见做法。
bool reIncludeSensitive(const std::string& target) {
  const size_t slash = target.find_last_of("/\\\\");
  const std::string name = slash == std::string::npos ? target : target.substr(slash + 1);
  return name == "assert.h" || name == "cassert";
}

}  // namespace
std::string Renderer::run() {
  if (!in_.sm || !in_.macros || !in_.includes) return std::string();
  // 每个头文件最多只展开一次；同一个文件再包含一次
  // 只会重复那些已经存在的声明。
  std::set<std::string> included_once;
  // 预处理器打开过的每一个头文件，按翻译单元中的顺序排列：对已经打开的头
  // 再写一条系统 include 行是空操作（它的守卫已定义），
  // 因此这行重复的 include 可以直接从输出里去掉。
  std::set<std::string> entered;
  // 缓存前缀已经打开过这些头文件，但它自己的那些 include 行仍然必须打印出来：
  // 输出里得把它们点名。因此这份初始集合是延迟合并进去的，
  // 就在前缀未覆盖的第一条 include 之前。
  std::set<std::string> preloaded;
  if (in_.preentered != nullptr)
    preloaded.insert(in_.preentered->begin(), in_.preentered->end());
  bool preloaded_merged = preloaded.empty();
  for (const IncludeRecord& inc : *in_.includes) {
    Piece piece;
    piece.offset = inc.offset;
    if (inc.keep) {
      piece.text = inc.text;
    } else if (inc.child_fid != 0) {
      piece.child = inc.child_fid;
    }
    // 只有用户文件参与去重：最终被输出的内容只有它们的内容，
    // 所以某个系统头先包含过 <string>，不能因此把自己用户头里的
    // 那条 <string> 吞掉。
    const std::string target = inc.child_path.empty() ? inc.target : inc.child_path;
    const bool in_prefix = in_.prefix_end_offset != 0 && inc.fid == in_.main_fid &&
                           inc.offset < in_.prefix_end_offset;
    if (!preloaded_merged && !in_prefix) {
      entered.insert(preloaded.begin(), preloaded.end());
      preloaded_merged = true;
    }
    const bool entered_before = !target.empty() && entered.count(target) != 0;
    if (inc.child_fid != 0 && !target.empty()) entered.insert(target);
    if (inc.keep && inc.system) {
      const std::string key = inc.target.empty() ? inc.text : inc.target;
      if (!reIncludeSensitive(key)) {
        // <bits/stdc++.h> 已经把 <cstddef> 之类都拉进来了；后面再显式写一行
        // 其中之一是多余的，所以直接丢掉，而不是打印一条重复的 include。
        if (entered_before && headerGuardOf(target).guarded()) continue;
        piece.dedupe_key = key;
      }
    }
    if (!inc.from_system && !target.empty()) {
      const bool first = included_once.insert(target).second;
      // 带守卫的头文件只能展开一次。没有守卫时预处理器确实会再贴一遍，
      // 这里照着它的行为做（这也正是 X-macro 风格的包含能继续工作的原因）。
      if (!first && headerGuardOf(target).guarded()) continue;
    }
    addPiece(inc.fid, piece);
  }
  collect(in_.tu);
  collectUsings();
  // #pragma 指令不对应任何声明，必须单独补回；只保留用户文件里的，#pragma once 由守卫
  // 机制处理，输出它没有意义。
  if (in_.pragmas != nullptr) {
    for (const PragmaRecord& p : *in_.pragmas) {
      if (p.text.empty()) continue;
      if (p.name == "once") continue;
      Piece piece;
      piece.offset = p.offset;
      piece.text = p.text;
      piece.block = false;
      addPiece(p.fid, piece);
    }
  }

  // 只有名字仍然出现在输出文本里的宏才保留；
  // 宏体也会喂进这个集合，所以不动点迭代能把传递引用一并保住。
  std::set<std::string> needed;
  for (const auto& entry : pieces_) {
    for (const Piece& piece : entry.second) {
      if (piece.child != 0) continue;
      scanIdents(piece.text, needed);
    }
  }
  const size_t count = in_.macros->size();
  std::vector<char> kept(count, 0);
  const auto isGuardDefine = [](const MacroRecord& m) {
    if (!m.empty) return false;
    const HeaderGuard guard = headerGuardOf(m.path);
    return !guard.macro.empty() && guard.macro == m.name;
  };
  // 按宏名建倒排表，再沿名字做广度优先扩展：每轮全扫 count 条宏在
  // 长依赖链上会退化成 O(宏数²)，而实际只需要处理「名字刚刚变成被引用」的那些。
  std::map<std::string, std::vector<size_t>> by_name;
  for (size_t i = 0; i < count; ++i) {
    const MacroRecord& m = (*in_.macros)[i];
    if (!m.name.empty()) by_name[m.name].push_back(i);
  }
  std::vector<std::string> pending(needed.begin(), needed.end());
  for (size_t pos = 0; pos < pending.size(); ++pos) {
    const auto hit = by_name.find(pending[pos]);
    if (hit == by_name.end()) continue;
    for (const size_t i : hit->second) {
      if (kept[i]) continue;
      const MacroRecord& m = (*in_.macros)[i];
      if (m.text.empty() || m.undef || isGuardDefine(m)) continue;
      kept[i] = 1;
      // 宏体里出现的名字也要继续检查：先把新增的名字收集起来再统一入队，
      // 避免在迭代同一个 vector 时触发扩容。
      std::set<std::string> introduced;
      scanIdents(m.text, introduced);
      for (const std::string& name : introduced) {
        if (needed.insert(name).second) pending.push_back(name);
      }
    }
  }
  std::set<std::string> defined;
  for (size_t i = 0; i < count; ++i) {
    const MacroRecord& m = (*in_.macros)[i];
    const bool dropped = !kept[i] && !m.undef;
    if (dropped) continue;
    if (m.text.empty() || isPragmaLine(m.text) || isGuardDefine(m)) continue;
    if (!kept[i] && !defined.count(m.name)) continue;  // 只有 #undef 而没有对应的 #define
    Piece piece;
    piece.offset = m.offset;
    piece.text = m.text;
    addPiece(m.fid, piece);
    if (!m.undef) defined.insert(m.name);
  }
  std::string out;
  emitFile(in_.main_fid, out, 0);
  while (!out.empty() && isBlank(out.back())) out.pop_back();
  if (!out.empty()) out.push_back(kLF);
  return normalizeEol(std::move(out));
}
}  // namespace

std::string renderTranslationUnit(const RenderInput& in) {
  Renderer renderer(in);
  return normalizeEol(renderer.run());
}

}  // namespace algocopy
