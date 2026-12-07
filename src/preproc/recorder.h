#pragma once
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/MacroInfo.h>
#include <clang/Lex/PPCallbacks.h>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace clang {
class Preprocessor;
}  // namespace clang

namespace algocopy {

// 用户文件里见到的一条 #define 或 #undef。
struct MacroRecord {
  std::string name;
  std::string text;   // 指令的完整原文，逐字保留（续行也保留）
  unsigned fid = 0;   // SourceManager 的 FileID 哈希
  unsigned offset = 0;
  unsigned order = 0;
  bool undef = false;
  bool empty = false;  // 无替换 token 的对象式宏
  bool system = false;
  std::string path;    // 该宏所在的文件
};

// 到处都能见到的（任意位置出现的）一条 #include 指令。
struct IncludeRecord {
  unsigned fid = 0;        // 发起包含的文件
  unsigned child_fid = 0;  // 实际进入的文件，未展开时为 0
  unsigned offset = 0;
  unsigned order = 0;
  bool keep = false;       // 原样保留该指令行（系统头）
  bool system = false;
  bool from_system = false;  // 发起包含的文件是系统头
  std::string target;      // 解析出的路径，找不到时为空
  std::string child_path;  // 被打开的那个文件的路径
  std::string text;        // 指令那一行
  unsigned line = 0;
  unsigned column = 0;
};

// 用户文件里见到的一条 #pragma 指令。这类指令影响编译行为（#pragma GCC optimize、
// #pragma GCC target、#pragma comment），但不对应任何声明，必须单独记录才能输出。
struct PragmaRecord {
  unsigned fid = 0;
  unsigned offset = 0;
  unsigned order = 0;
  std::string text;  // 整行原文（含续行）
  std::string name;  // pragma 之后的第一个标识符，用于识别 once/naming
};

// 用户文件里被预处理丢弃的一段字节区间
// （被跳过的 #if 分支，或条件指令所在的那一行）。
struct MaskRange {
  unsigned fid = 0;
  unsigned begin = 0;
  unsigned end = 0;
};

class Recorder : public clang::PPCallbacks {
 public:
  explicit Recorder(clang::SourceManager& sm);

  // 用来区分编译器预定义的宏（__linux__、_WIN32 等）
  // 与用户通过 -D/-U 控制的那一批。
  void setPreprocessor(clang::Preprocessor* pp) { pp_ = pp; }

  // 用户通过 -D/-U 控制的宏名：以它们为条件的判断是用户有意为之的。
  void setAssumedMacros(std::vector<std::string> names) { assumed_ = std::move(names); }

  void FileChanged(clang::SourceLocation loc, FileChangeReason reason,
                   clang::SrcMgr::CharacteristicKind file_type,
                   clang::FileID prev_fid) override;

  void InclusionDirective(clang::SourceLocation hash_loc, const clang::Token& include,
                          clang::StringRef file_name, bool is_angled,
                          clang::CharSourceRange name_range,
                          clang::OptionalFileEntryRef file,
                          clang::StringRef search_path, clang::StringRef relative_path,
                          const clang::Module* imported, bool module_imported,
                          clang::SrcMgr::CharacteristicKind kind) override;

  void If(clang::SourceLocation loc, clang::SourceRange cond,
          ConditionValueKind value) override;
  void Elif(clang::SourceLocation loc, clang::SourceRange cond,
            ConditionValueKind value, clang::SourceLocation if_loc) override;
  void Ifdef(clang::SourceLocation loc, const clang::Token& name,
             const clang::MacroDefinition& md) override;
  void Ifndef(clang::SourceLocation loc, const clang::Token& name,
              const clang::MacroDefinition& md) override;
  void Elifdef(clang::SourceLocation loc, const clang::Token& name,
               const clang::MacroDefinition& md) override;
  void Elifdef(clang::SourceLocation loc, clang::SourceRange cond,
               clang::SourceLocation if_loc) override;
  void Elifndef(clang::SourceLocation loc, const clang::Token& name,
                const clang::MacroDefinition& md) override;
  void Elifndef(clang::SourceLocation loc, clang::SourceRange cond,
                clang::SourceLocation if_loc) override;
  void Else(clang::SourceLocation loc, clang::SourceLocation if_loc) override;
  void Endif(clang::SourceLocation loc, clang::SourceLocation if_loc) override;
  void SourceRangeSkipped(clang::SourceRange range,
                          clang::SourceLocation endif_loc) override;

  void PragmaDirective(clang::SourceLocation loc,
                       clang::PragmaIntroducerKind introducer) override;

  void MacroDefined(const clang::Token& name, const clang::MacroDirective* md) override;
  void MacroUndefined(const clang::Token& name, const clang::MacroDefinition& md,
                      const clang::MacroDirective* undef) override;

  // 把每条 include 指令与它打开的 FileID 关联起来。
  void finalize();
  void detectCycles();

  const std::vector<MacroRecord>& macros() const { return macros_; }
  const std::vector<IncludeRecord>& includes() const { return includes_; }
  const std::map<unsigned, unsigned>& enterOrder() const { return enter_order_; }
  const std::vector<std::string>& errors() const { return errors_; }
  const std::vector<MaskRange>& masks() const { return masks_; }
  const std::vector<PragmaRecord>& pragmas() const { return pragmas_; }
  const std::vector<std::string>& warnings() const { return warnings_; }
  unsigned fileCount() const { return static_cast<unsigned>(file_ids_.size()); }
  // 预处理期间打开过的所有文件，供渲染阶段把 FileID 哈希映射回路径（--line-directives）。
  const std::vector<clang::FileID>& fileIds() const { return file_ids_; }

  static unsigned hashOf(clang::FileID fid) { return fid.getHashValue(); }

 private:
  std::string lineText(clang::FileID fid, unsigned offset) const;
  // 同一个 FileID 的规范化路径只需算一次：normalizePath 会走
  // weakly_canonical，而预处理回调的每条 include/宏都问一次。
  const std::string& pathOfFid(clang::FileID fid) const;
  void maskDirective(clang::SourceLocation loc);
  void maskSpan(clang::SourceLocation begin, clang::SourceLocation end);
  void checkCondition(clang::SourceLocation loc, clang::SourceRange cond);
  void checkName(clang::SourceLocation loc, llvm::StringRef name);

  clang::SourceManager& sm_;
  std::vector<MacroRecord> macros_;
  std::vector<IncludeRecord> includes_;
  std::vector<clang::FileID> file_ids_;
  std::vector<std::string> errors_;
  std::vector<MaskRange> masks_;
  std::vector<PragmaRecord> pragmas_;
  std::vector<std::string> warnings_;
  std::set<std::string> warned_;
  std::set<unsigned> user_files_;
  std::set<std::string> source_macros_;
  std::vector<std::string> assumed_;
  clang::Preprocessor* pp_ = nullptr;
  std::map<unsigned, unsigned> enter_order_;
  mutable std::map<unsigned, std::string> path_cache_;
  unsigned order_ = 0;
};

}  // namespace algocopy
