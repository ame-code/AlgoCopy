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

// 在用户声明（非系统声明）之间建立“声明 A 引用声明 B”的边。
class GraphVisitor : public clang::RecursiveASTVisitor<GraphVisitor> {
 public:
  GraphVisitor(clang::ASTContext& ctx, const clang::SourceManager& sm)
      : ctx_(ctx), sm_(sm) {}

  bool shouldVisitTemplateInstantiations() const { return true; }
  bool shouldVisitImplicitCode() const { return true; }

  bool TraverseDecl(clang::Decl* d);
  bool traverseContents(clang::Decl* d);
  bool TraverseStmt(clang::Stmt* s);
  // 写出来的类型同样会引用声明：一个别名、一个拿来当参数的类型、
  // 一个模板实参。少了这一步，被保留的类仍然提到的那个别名可能被裁掉，
  // 展开后的文件就编译不过了。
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

  // 当前正在遍历其函数体/初始化式的那个声明。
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
