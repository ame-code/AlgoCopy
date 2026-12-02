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

// One #define or #undef seen in a user file.
struct MacroRecord {
  std::string name;
  std::string text;   // full directive text, verbatim (continuations kept)
  unsigned fid = 0;   // SourceManager FileID hash
  unsigned offset = 0;
  unsigned order = 0;
  bool undef = false;
  bool empty = false;  // object-like macro with no replacement tokens
  bool system = false;
  std::string path;    // file the macro lives in
};

// One #include directive seen anywhere.
struct IncludeRecord {
  unsigned fid = 0;        // including file
  unsigned child_fid = 0;  // file that was entered, 0 when not expanded
  unsigned offset = 0;
  unsigned order = 0;
  bool keep = false;       // keep the directive line verbatim (system header)
  bool system = false;
  bool from_system = false;  // the including file is a system header
  std::string target;      // resolved path, empty when not found
  std::string child_path;  // path of the file that was opened
  std::string text;        // the directive line
  unsigned line = 0;
  unsigned column = 0;
};

// One #pragma directive seen in a user file. 这类指令影响编译行为（#pragma GCC optimize、
// #pragma GCC target、#pragma comment），但不对应任何声明，必须单独记录才能输出。
struct PragmaRecord {
  unsigned fid = 0;
  unsigned offset = 0;
  unsigned order = 0;
  std::string text;  // 整行原文（含续行）
  std::string name;  // pragma 之后的第一个标识符，用于识别 once/naming
};

// A byte range of a user file whose text preprocessing discarded
// (a skipped #if branch, or a conditional directive line).
struct MaskRange {
  unsigned fid = 0;
  unsigned begin = 0;
  unsigned end = 0;
};

class Recorder : public clang::PPCallbacks {
 public:
  explicit Recorder(clang::SourceManager& sm);

  // Needed to tell compiler-predefined macros (__linux__, _WIN32, ...) from
  // the ones the user controls with -D/-U.
  void setPreprocessor(clang::Preprocessor* pp) { pp_ = pp; }

  // Names the user controls with -D/-U: conditions on them are intentional.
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

  // Links every include directive with the FileID it opened.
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

  static unsigned hashOf(clang::FileID fid) { return fid.getHashValue(); }

 private:
  std::string lineText(clang::FileID fid, unsigned offset) const;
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
  unsigned order_ = 0;
};

}  // namespace algocopy
