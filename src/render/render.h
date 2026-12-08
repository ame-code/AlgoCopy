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

// 渲染器重建翻译单元时所需的全部输入。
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
  // 预编译前缀在本文件之前已经打开过的头文件。
  const std::vector<std::string>* preentered = nullptr;
  // 缓存前缀所覆盖的开头那段系统 include 的字节长度；
  // 未使用预编译头时为 0。
  unsigned prefix_end_offset = 0;
  unsigned main_fid = 0;
  // 预处理打开过的文件，用来把 FileID 哈希还原成路径；--line-directives 需要它。
  const std::vector<clang::FileID>* fids = nullptr;
  // 用户的 -I 搜索目录；--keep-conditions 拼接时用来解析来自 -I 的本地头。
  const std::vector<std::string>* include_dirs = nullptr;
  // 在每个片段前插入 #line，让编译器的诊断指向原始文件与行号。
  bool line_directives = false;
};

std::string renderTranslationUnit(const RenderInput& in);

// --keep-conditions 走的兜底路径：直接拼接原始文件文本，
// 保留所有指令与所有声明。
std::string renderConcatTranslationUnit(const RenderInput& in);

}  // namespace algocopy
