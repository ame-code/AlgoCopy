#pragma once
#include <string>
#include <vector>

#include "driver/options.h"

namespace algocopy {

// Diagnostics counters reported by --verbose.
struct ExpandStats {
  unsigned included_files = 0;
  unsigned dropped_decls = 0;
  unsigned kept_decls = 0;
};

struct ExpandResult {
  std::string code;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
  unsigned included_files = 0;
  unsigned dropped_decls = 0;
  unsigned kept_decls = 0;
};

// Runs the whole pipeline: parse, collect, filter, render.
ExpandResult expandTranslationUnit(const Options& opts, const char* argv0);

// --verify 的实现：把展开结果写进临时文件，交给目标编译器做一次 -fsyntax-only。
// 失败时把编译器的诊断放进 errors（每条已带 algocopy: verify 前缀），返回 false。
bool verifyExpandedCode(const Options& opts, const std::string& code,
                        std::vector<std::string>* errors);

}  // namespace algocopy
