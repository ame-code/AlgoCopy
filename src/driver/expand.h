#pragma once
#include <string>
#include <vector>

#include "driver/options.h"

namespace algocopy {

// --verbose 报告的诊断计数。
struct ExpandStats {
  unsigned included_files = 0;
  unsigned dropped_decls = 0;
  unsigned kept_decls = 0;
  // 本次展开读进来的用户头文件路径（不含主文件），去重后按首次出现的顺序。
  std::vector<std::string> user_files;
};

struct ExpandResult {
  std::string code;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
  unsigned included_files = 0;
  unsigned dropped_decls = 0;
  unsigned kept_decls = 0;
  // 参与本次展开的用户文件，按路径去重，主文件排在最前。
  std::vector<std::string> files;
};

// 跑完整条流水线：解析、收集、裁剪、渲染。
ExpandResult expandTranslationUnit(const Options& opts, const char* argv0);

// 展开与 --verify 共用的用户侧编译参数：-std、-I、-D、-U，以及默认的 ONLINE_JUDGE。
// 两边走同一个函数，避免「展开按一套宏求值、verify 按另一套检查」这类漂移。
std::vector<std::string> userCompileArgs(const Options& opts);

// --verify 的实现：把展开结果写进临时文件，交给目标编译器做一次 -fsyntax-only。
// 失败时把编译器的诊断放进 errors（每条已带 algocopy: verify 前缀），返回 false。
// isolated 为真时不带任何 -I/-D/-U，只保留 -std 与默认 ONLINE_JUDGE——用于模拟
// OJ 环境、证明展开结果不依赖本地头文件（残留 #include "用户头" 会因此失败）。
bool verifyExpandedCode(const Options& opts, const std::string& code,
                        std::vector<std::string>* errors, bool isolated = false);

}  // namespace algocopy
