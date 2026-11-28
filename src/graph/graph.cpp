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

// Function and variable bodies, plus the body of the templated declaration a
// TemplateDecl wraps. A FunctionTemplateDecl is neither a DeclContext nor a
// FunctionDecl, so without this branch a template body contributes no edges and
// the functions it calls would be pruned even though the template is used.
bool GraphVisitor::traverseContents(Decl* d) {
  if (const auto* cd = dyn_cast<ConceptDecl>(d))
    return TraverseStmt(cd->getConstraintExpr());
  if (const auto* fd = dyn_cast<FunctionDecl>(d)) {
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
  // Default template arguments are part of the emitted text, so they count too.
  if (auto* params = td->getTemplateParameters()) {
    for (unsigned i = 0; i < params->size(); ++i) {
      if (auto* nt = dyn_cast<NonTypeTemplateParmDecl>(params->getParam(i))) {
        traverseDeclaredType(nt);
        if (!nt->hasDefaultArgument()) continue;
        const TemplateArgument& arg = nt->getDefaultArgument().getArgument();
        if (const Expr* init = arg.getAsExpr())
          if (!TraverseStmt(const_cast<Expr*>(init))) return false;
      }
    }
  }
  Decl* inner = td->getTemplatedDecl();
  if (inner == nullptr) return true;
  // A FunctionDecl is itself a DeclContext (its parameter scope), so a body has
  // to be recognised before the generic container branch below.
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
namespace {

// Every declaration mentioned by a written type: TypedefType/RecordType/EnumType
// sugar, template arguments and the pieces of a function type.
void collectTypeDecls(QualType type, std::vector<const Decl*>& out, int depth) {
  if (type.isNull() || depth > 12) return;
  const Type* ty = type.getTypePtrOrNull();
  if (ty == nullptr) return;
  if (const auto* tt = ty->getAs<TypedefType>()) out.push_back(tt->getDecl());
  if (const auto* rt = ty->getAs<RecordType>()) out.push_back(rt->getDecl());
  if (const auto* et = ty->getAs<EnumType>()) out.push_back(et->getDecl());
  if (const auto* at = ty->getAs<AutoType>()) {
    if (!at->getDeducedType().isNull()) collectTypeDecls(at->getDeducedType(), out, depth + 1);
  }
  if (const auto* dt = ty->getAs<DeducedTemplateSpecializationType>()) {
    if (const auto* td = dt->getTemplateName().getAsTemplateDecl()) out.push_back(td);
    collectTypeDecls(dt->getDeducedType(), out, depth + 1);
  }
  if (const auto* ft = ty->getAs<FunctionProtoType>()) {
    collectTypeDecls(ft->getReturnType(), out, depth + 1);
    for (QualType p : ft->param_types()) collectTypeDecls(p, out, depth + 1);
  }
  if (const auto* pt = ty->getAs<ParenType>()) collectTypeDecls(pt->getInnerType(), out, depth + 1);
  if (const auto* at = ty->getAs<AttributedType>()) collectTypeDecls(at->getModifiedType(), out, depth + 1);
  if (const auto* tst = ty->getAs<TemplateSpecializationType>()) {
    if (const TemplateDecl* td = tst->getTemplateName().getAsTemplateDecl()) out.push_back(td);
    for (const TemplateArgument& arg : tst->template_arguments()) {
      if (arg.getKind() == TemplateArgument::Type) {
        collectTypeDecls(arg.getAsType(), out, depth + 1);
      } else if (arg.getKind() == TemplateArgument::Template) {
        if (const TemplateDecl* atd = arg.getAsTemplate().getAsTemplateDecl()) out.push_back(atd);
      }
    }
  }
}

}  // namespace

bool GraphVisitor::TraverseTypeLoc(TypeLoc loc, bool traverseQualifier) {
  if (!loc.isNull()) {
    std::vector<const Decl*> decls;
    collectTypeDecls(loc.getType(), decls, 0);
    for (const Decl* d : decls) addEdge(owner_, d);
  }
  return RecursiveASTVisitor::TraverseTypeLoc(loc, traverseQualifier);
}

void GraphVisitor::traverseDeclaredType(Decl* d) {
  if (auto* fd = dyn_cast<FunctionDecl>(d)) {
    for (ParmVarDecl* param : fd->parameters()) {
      if (TypeSourceInfo* tsi = param->getTypeSourceInfo()) TraverseTypeLoc(tsi->getTypeLoc());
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
    // A forward declaration has no definition, and bases() asserts on that.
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
