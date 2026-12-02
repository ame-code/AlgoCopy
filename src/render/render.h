#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "preproc/recorder.h"

namespace algocopy {

// Everything the renderer needs to rebuild the translation unit.
struct RenderInput {
  clang::SourceManager* sm = nullptr;
  clang::ASTContext* ctx = nullptr;
  clang::TranslationUnitDecl* tu = nullptr;
  const std::vector<MacroRecord>* macros = nullptr;
  const std::vector<IncludeRecord>* includes = nullptr;
  const std::vector<MaskRange>* masks = nullptr;
  // 用户的 #pragma 指令（#pragma GCC optimize/target 等），不对应声明但影响编译行为。
  const std::vector<PragmaRecord>* pragmas = nullptr;
  const std::set<const clang::Decl*>* valid = nullptr;
  // 用户为库模板写的特化（如 std::formatter<Point>）：它们的家族根位于系统头，是否输出
  // 要按特化逐个判断——pending 中的候选只在 kept 里时才输出。为空表示不做该过滤。
  const std::set<const clang::Decl*>* pendingSpecializations = nullptr;
  const std::set<const clang::Decl*>* keptSpecializations = nullptr;
  // Headers the precompiled prefix already opened before this file.
  const std::vector<std::string>* preentered = nullptr;
  // Byte length of the leading system includes the cached prefix covers; 0 when
  // no precompiled header was used.
  unsigned prefix_end_offset = 0;
  unsigned main_fid = 0;
};

std::string renderTranslationUnit(const RenderInput& in);

// Fallback used by --keep-conditions: splices raw file text, keeping every
// directive and every declaration.
std::string renderConcatTranslationUnit(const RenderInput& in);

}  // namespace algocopy
