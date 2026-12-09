#include "graph/graph.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/TemplateBase.h>
#include <clang/AST/Type.h>
#include <clang/AST/TypeLoc.h>

#include "analysis/family.h"

namespace algocopy {

using namespace clang;

bool GraphVisitor::isSystemLoc(SourceLocation loc) const {
  if (loc.isInvalid()) return true;
  loc = sm_.getExpansionLoc(loc);
  return sm_.isInSystemHeader(loc) || sm_.isWrittenInScratchSpace(loc);
}

bool GraphVisitor::isSystem(const Decl* d) const {
  if (!d) return true;
  if (d->isImplicit() && !d->getLocation().isValid()) return true;
  return isSystemLoc(d->getLocation());
}

bool GraphVisitor::TraverseDecl(Decl* d) {
  if (!d) return true;
  if (!isa<TranslationUnitDecl>(d) && isSystem(d)) return true;
  const Decl* saved = owner_;
  const int savedDepth = depth_;
  // 局部声明和类成员随其外层源码一起输出，其引用也必须可达。
  if (saved && (d->getDeclContext()->isFunctionOrMethod() || isa<CXXRecordDecl>(saved) ||
                isa<ClassTemplateDecl>(saved)))
    addEdge(saved, d);
  owner_ = d->getCanonicalDecl();
  ++depth_;
  bool ok = true;
  if (auto* dc = dyn_cast<DeclContext>(d)) {
    for (Decl* child : dc->decls()) {
      if (!TraverseDecl(child)) { ok = false; break; }
    }
  }
  if (auto* fr = dyn_cast<FriendDecl>(d)) {
    if (auto* target = fr->getFriendDecl()) {
      if (saved) addEdge(saved, target);
      if (ok) ok = TraverseDecl(target);
    }
  }
  if (ok) traverseDeclaredType(d);
  if (ok) ok = traverseContents(d);
  if (depth_ == savedDepth + 1) owner_ = saved;
  depth_ = savedDepth;
  return ok;
}

// 函数体与变量体，以及 TemplateDecl 所包裹的那个被模板化声明的函数体。
// FunctionTemplateDecl 既不是 DeclContext 也不是 FunctionDecl，
// 缺了这一分支，模板体贡献不出任何边，它调用的函数即使模板被用到也会被裁掉。
bool GraphVisitor::traverseContents(Decl* d) {
  if (const auto* cd = dyn_cast<ConceptDecl>(d))
    return TraverseStmt(cd->getConstraintExpr());
  // static_assert 的条件表达式里可能引用 concept（static_assert(Addable<int>)），
  // 它既不是语句上下文也不是函数体，只有显式处理才会记下这条引用。
  if (const auto* sa = dyn_cast<StaticAssertDecl>(d))
    return TraverseStmt(const_cast<Expr*>(sa->getAssertExpr()));
  if (const auto* fd = dyn_cast<FunctionDecl>(d)) {
    // 用户写的自由运算符只能通过 ADL 被标准库算法找到（std::sort 走 std::less<void>、
    // std::map 走 std::less、std::find 走 std::equal_to<void>），这些调用发生在系统头的
    // 模板体内，遍历时被过滤掉。所以改为从「参数里的用户类型」指向该运算符：类型被保留，
    // 它的运算符就跟着保留。成员运算符随类一起输出，不在此列。
    if (fd->isOverloadedOperator() && !isa<CXXMethodDecl>(fd)) {
      for (const ParmVarDecl* param : fd->parameters()) {
        std::vector<const Decl*> types;
        collectTypeDecls(param->getType(), types);
        for (const Decl* t : types) {
          const auto* rec = dyn_cast<CXXRecordDecl>(t);
          if (rec == nullptr || !rec->isCompleteDefinition()) continue;
          addEdge(rec, fd);
        }
      }
    }
    if (const auto* clause = fd->getTrailingRequiresClause().ConstraintExpr)
      if (!TraverseStmt(const_cast<Expr*>(clause))) return false;
    if (fd->doesThisDeclarationHaveABody() && fd->isThisDeclarationADefinition())
      return TraverseStmt(fd->getBody());
    return true;
  }
  if (const auto* vd = dyn_cast<VarDecl>(d)) {
    if (vd->hasInit()) return TraverseStmt(const_cast<Expr*>(vd->getInit()));
    return true;
  }
  auto* td = dyn_cast<TemplateDecl>(d);
  if (!td) return true;
  // 默认模板实参同样是输出文本的一部分，所以也要算作引用。
  // 模板参数上的约束（`template <Addable T>`、`template <class T> requires Addable<T>`）
  // 同样是输出文本的一部分：交给基类遍历参数声明，才能访问到其中的 concept 引用。
  if (auto* params = td->getTemplateParameters()) {
    // 参数的拥有者改记为模板本身：参数自己不在 valid 里，若边挂在参数上，
    // 约束里引用的 concept 就永远不会被判为「被引用」。
    const Decl* savedOwner = owner_;
    owner_ = td->getCanonicalDecl();
    const bool ok = [&] {
      for (unsigned i = 0; i < params->size(); ++i) {
        NamedDecl* param = params->getParam(i);
        if (param == nullptr) continue;
        if (!RecursiveASTVisitor::TraverseDecl(param)) return false;
      }
      return true;
    }();
    owner_ = savedOwner;
    if (!ok) return false;
    // `template <class T> requires Addable<T>` 的约束挂在参数列表上，而不是函数上。
    if (Expr* head = params->getRequiresClause()) {
      const Decl* saved = owner_;
      owner_ = td->getCanonicalDecl();
      const bool okHead = TraverseStmt(head);
      owner_ = saved;
      if (!okHead) return false;
    }
  }
  Decl* inner = td->getTemplatedDecl();
  if (inner == nullptr) return true;
  // FunctionDecl 本身就是 DeclContext（它的参数作用域），所以必须先认出函数体，
  // 再落到下面那个通用容器分支。
  if (isa<FunctionDecl>(inner) || isa<VarDecl>(inner)) return traverseContents(inner);
  traverseDeclaredType(inner);
  if (auto* idc = dyn_cast<DeclContext>(inner)) {
    for (Decl* child : idc->decls()) {
      if (!TraverseDecl(child)) return false;
    }
    return true;
  }
  return traverseContents(inner);
}
bool GraphVisitor::TraverseTypeLoc(TypeLoc loc, bool traverseQualifier) {
  if (!loc.isNull()) {
    std::vector<const Decl*> decls;
    // 复用 analysis/family.h 里的共享实现，避免同名函数重载歧义。
    collectTypeDecls(loc.getType(), decls);
    for (const Decl* d : decls) addEdge(owner_, d);
  }
  return RecursiveASTVisitor::TraverseTypeLoc(loc, traverseQualifier);
}

void GraphVisitor::traverseDeclaredType(Decl* d) {
  if (auto* fd = dyn_cast<FunctionDecl>(d)) {
    for (ParmVarDecl* param : fd->parameters()) {
      if (TypeSourceInfo* tsi = param->getTypeSourceInfo()) TraverseTypeLoc(tsi->getTypeLoc());
    }
    // 返回类型同样写进输出：普通写法与 `auto f() -> T` 尾置写法都要记下依赖，
    // 否则返回类型里用到的别名/类型定义会在可达性分析里被当作未引用而裁掉。
    bool handled_return = false;
    if (TypeSourceInfo* ftsi = fd->getTypeSourceInfo()) {
      TypeLoc tl = ftsi->getTypeLoc();
      if (auto fn = tl.getAs<FunctionTypeLoc>()) {
        TypeLoc ret = fn.getReturnLoc();
        if (!ret.isNull()) {
          TraverseTypeLoc(ret);
          handled_return = true;
        }
      }
    }
    if (!handled_return) {
      std::vector<const Decl*> decls;
      collectTypeDecls(fd->getReturnType(), decls);
      for (const Decl* decl : decls) addEdge(owner_, decl);
    }
    return;
  }
  if (auto* dd = dyn_cast<DeclaratorDecl>(d)) {
    if (TypeSourceInfo* tsi = dd->getTypeSourceInfo()) TraverseTypeLoc(tsi->getTypeLoc());
    return;
  }
  if (auto* td = dyn_cast<TypedefNameDecl>(d)) {
    if (TypeSourceInfo* tsi = td->getTypeSourceInfo()) TraverseTypeLoc(tsi->getTypeLoc());
    return;
  }
  if (const auto* spec = dyn_cast<ClassTemplatePartialSpecializationDecl>(d)) {
    if (const auto* args = spec->getTemplateArgsAsWritten())
      for (const auto& arg : args->arguments()) TraverseTemplateArgumentLoc(arg);
  }
  if (auto* cd = dyn_cast<CXXRecordDecl>(d)) {
    // 前置声明没有定义，而 bases() 会在这种情况下断言。
    if (!cd->hasDefinition()) return;
    for (const CXXBaseSpecifier& base : cd->bases()) {
      if (TypeSourceInfo* tsi = base.getTypeSourceInfo()) TraverseTypeLoc(tsi->getTypeLoc());
    }
  }
}

bool GraphVisitor::TraverseStmt(Stmt* s) {
  if (!s) return true;
  if (isSystemLoc(s->getBeginLoc())) return true;
  return RecursiveASTVisitor::TraverseStmt(s);
}

void GraphVisitor::addEdge(const Decl* from, const Decl* to) {
  if (!from || !to) return;
  from = familyRoot(from);
  to = familyRoot(to);
  if (!from || !to) return;
  if (from == to) return;
  if (isSystem(to)) return;
  edges_[from].insert(to);
}

const Decl* GraphVisitor::outerDecl(const Decl* d) const {
  const DeclContext* dc = d->getDeclContext();
  while (dc && !dc->isTranslationUnit()) {
    if (const auto* nd = Decl::castFromDeclContext(dc)) {
      if (!isSystem(nd)) return nd;
    }
    dc = dc->getParent();
  }
  return nullptr;
}

bool GraphVisitor::VisitDecl(Decl* d) {
  if (isSystem(d)) return true;
  if (const Decl* outer = outerDecl(d)) addEdge(d, outer);
  return true;
}

bool GraphVisitor::VisitStmt(Stmt* s) {
  const Decl* owner = owner_;
  if (const auto* ref = dyn_cast<DeclRefExpr>(s)) {
    addEdge(owner, ref->getDecl());
  } else if (const auto* mem = dyn_cast<MemberExpr>(s)) {
    addEdge(owner, mem->getMemberDecl());
  }
  return true;
}

bool GraphVisitor::VisitConceptReference(ConceptReference* ref) {
  addEdge(owner_, ref->getNamedConcept());
  return true;
}

bool GraphVisitor::VisitCallExpr(CallExpr* e) {
  if (const FunctionDecl* fd = e->getDirectCallee()) addEdge(owner_, fd);
  return true;
}

bool GraphVisitor::VisitCastExpr(CastExpr* e) {
  QualType t = e->getType();
  if (const auto* tag = t->getAs<TagType>()) {
    addEdge(owner_, tag->getDecl());
  }
  return true;
}

bool GraphVisitor::VisitCXXConstructExpr(CXXConstructExpr* e) {
  addEdge(owner_, e->getConstructor());
  return true;
}

bool GraphVisitor::VisitUnresolvedLookupExpr(UnresolvedLookupExpr* e) {
  for (const NamedDecl* nd : e->decls()) addEdge(owner_, nd);
  return true;
}

bool GraphVisitor::VisitVarDecl(VarDecl* d) {
  QualType t = d->getType();
  if (const auto* tag = t->getAs<TagType>()) addEdge(owner_, tag->getDecl());
  if (const auto* fns = t->getAs<FunctionType>()) {
    if (const auto* tag = fns->getReturnType()->getAs<TagType>()) addEdge(owner_, tag->getDecl());
  }
  return true;
}

}  // namespace algocopy
