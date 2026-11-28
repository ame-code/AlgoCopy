#pragma once
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/DenseSet.h>
#include <vector>

namespace algocopy {

using EdgeSet = llvm::DenseSet<const clang::Decl*>;

// Builds "decl A references decl B" edges over user (non-system) declarations.
class GraphVisitor : public clang::RecursiveASTVisitor<GraphVisitor> {
 public:
  GraphVisitor(clang::ASTContext& ctx, const clang::SourceManager& sm)
      : ctx_(ctx), sm_(sm) {}

  bool shouldVisitTemplateInstantiations() const { return true; }
  bool shouldVisitImplicitCode() const { return true; }

  bool TraverseDecl(clang::Decl* d);
  bool traverseContents(clang::Decl* d);
  bool TraverseStmt(clang::Stmt* s);
  // Written types reference decls too: an alias, a class used as a parameter,
  // a template argument. Without this the alias a kept class still mentions
  // could be pruned and the expanded file would not compile.
  bool TraverseTypeLoc(clang::TypeLoc loc, bool traverseQualifier = true);

  bool VisitDecl(clang::Decl* d);
  bool VisitStmt(clang::Stmt* s);
  bool VisitConceptReference(clang::ConceptReference* ref);
  bool VisitCallExpr(clang::CallExpr* e);
  bool VisitCastExpr(clang::CastExpr* e);
  bool VisitCXXConstructExpr(clang::CXXConstructExpr* e);
  bool VisitVarDecl(clang::VarDecl* d);
  bool VisitUnresolvedLookupExpr(clang::UnresolvedLookupExpr* e);

  bool isSystem(const clang::Decl* d) const;
  bool isSystemLoc(clang::SourceLocation loc) const;

  // Decl whose body/initializer is currently being traversed.
  const clang::Decl* currentOwner() const { return owner_; }
  void setOwner(const clang::Decl* d) { owner_ = d; }

  llvm::DenseMap<const clang::Decl*, EdgeSet>& edges() { return edges_; }

 private:
  void addEdge(const clang::Decl* from, const clang::Decl* to);
  void addTypeEdges(clang::QualType type);
  void traverseDeclaredType(clang::Decl* d);
  const clang::Decl* outerDecl(const clang::Decl* d) const;

  clang::ASTContext& ctx_;
  const clang::SourceManager& sm_;
  llvm::DenseMap<const clang::Decl*, EdgeSet> edges_;
  const clang::Decl* owner_ = nullptr;
  int depth_ = 0;
};

}  // namespace algocopy
