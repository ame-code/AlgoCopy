#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/DenseSet.h>
#include <set>
#include <vector>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceManager.h>

namespace algocopy {

using EdgeMap = llvm::DenseMap<const clang::Decl*, llvm::DenseSet<const clang::Decl*>>;

// Declaration-level reachability closure starting from main().
class ValidSet {
 public:
  ValidSet(const EdgeMap& edges, clang::TranslationUnitDecl* tu, clang::ASTContext& ctx);

  void run();

  bool valid(const clang::Decl* d) const { return valid_.count(d) != 0; }
  const std::set<const clang::Decl*>& decls() const { return valid_; }

  // 用户为库模板写的特化（家族根在系统头里，如 std::formatter<Point>）不能靠引用边
  // 存活，需要单独判定：只有它适配的用户声明确实存活时才输出。pending 收录所有这类
  // 特化，kept 收录最终决定保留的那些；渲染阶段据此过滤同一家族里没被用到的特化。
  const std::set<const clang::Decl*>& pendingSpecializations() const { return pending_; }
  const std::set<const clang::Decl*>& keptSpecializations() const { return specs_; }

 private:
  void push(const clang::Decl* d);
  void drain();

  void addRoots();
  void collectRoots(clang::DeclContext* dc);
  bool isUserDecl(const clang::Decl* d) const;
  bool adaptsLiveDecl(const clang::ClassTemplateSpecializationDecl* spec) const;

  const EdgeMap& edges_;
  clang::TranslationUnitDecl* tu_;
  clang::ASTContext& ctx_;
  std::set<const clang::Decl*> valid_;
  std::vector<const clang::Decl*> work_;
  std::set<const clang::Decl*> pending_;
  std::set<const clang::Decl*> specs_;
};

}  // namespace algocopy
