#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/DenseSet.h>
#include <set>
#include <vector>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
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

 private:
  void push(const clang::Decl* d);

  void addRoots();
  void collectRoots(clang::DeclContext* dc);
  bool isUserDecl(const clang::Decl* d) const;

  const EdgeMap& edges_;
  clang::TranslationUnitDecl* tu_;
  clang::ASTContext& ctx_;
  std::set<const clang::Decl*> valid_;
  std::vector<const clang::Decl*> work_;
};

}  // namespace algocopy
