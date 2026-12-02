#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Type.h>
#include <vector>

namespace algocopy {

// Maps a declaration to the declaration that stands for its whole family:
// template instantiations and explicit specializations point at the primary
// template, everything else at itself (canonicalized).
inline const clang::Decl* familyRoot(const clang::Decl* d) {
  if (!d) return nullptr;
  if (const auto* ftd = clang::dyn_cast<clang::FunctionTemplateDecl>(d))
    return ftd->getTemplatedDecl()->getCanonicalDecl();
  if (const auto* ctd = clang::dyn_cast<clang::ClassTemplateDecl>(d))
    return ctd->getTemplatedDecl()->getCanonicalDecl();
  if (const auto* vtd = clang::dyn_cast<clang::VarTemplateDecl>(d))
    return vtd->getTemplatedDecl()->getCanonicalDecl();
  if (const auto* tad = clang::dyn_cast<clang::TypeAliasTemplateDecl>(d))
    return tad->getTemplatedDecl()->getCanonicalDecl();
  if (const auto* fd = clang::dyn_cast<clang::FunctionDecl>(d)) {
    if (fd->isTemplateInstantiation() || fd->isFunctionTemplateSpecialization()) {
      if (const clang::FunctionDecl* pattern = fd->getTemplateInstantiationPattern())
        return pattern->getCanonicalDecl();
    }
  }
  if (const auto* spec = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(d)) {
    if (const clang::ClassTemplateDecl* tmpl = spec->getSpecializedTemplate())
      return tmpl->getTemplatedDecl()->getCanonicalDecl();
  }
  if (const auto* spec = clang::dyn_cast<clang::VarTemplateSpecializationDecl>(d)) {
    if (const clang::VarTemplateDecl* tmpl = spec->getSpecializedTemplate())
      return tmpl->getTemplatedDecl()->getCanonicalDecl();
  }
  return d->getCanonicalDecl();
}

// 一个书写出来的类型所提及的全部声明：typedef/record/enum 语法糖、模板实参，以及
// 函数类型的各个组成部分。depth 限制递归深度，避免病态类型导致栈溢出。
inline void collectTypeDecls(clang::QualType type, std::vector<const clang::Decl*>& out,
                             int depth = 0) {
  if (type.isNull() || depth > 12) return;
  const clang::Type* ty = type.getTypePtrOrNull();
  if (ty == nullptr) return;
  if (const auto* tt = ty->getAs<clang::TypedefType>()) out.push_back(tt->getDecl());
  if (const auto* rt = ty->getAs<clang::RecordType>()) out.push_back(rt->getDecl());
  if (const auto* et = ty->getAs<clang::EnumType>()) out.push_back(et->getDecl());
  if (const auto* at = ty->getAs<clang::AutoType>()) {
    if (!at->getDeducedType().isNull()) collectTypeDecls(at->getDeducedType(), out, depth + 1);
  }
  if (const auto* dt = ty->getAs<clang::DeducedTemplateSpecializationType>()) {
    if (const auto* td = dt->getTemplateName().getAsTemplateDecl()) out.push_back(td);
    collectTypeDecls(dt->getDeducedType(), out, depth + 1);
  }
  // 引用与指针在参数类型里很常见（`operator<(const Item&, const Item&)`），
  // 只有剥掉这一层才能看到被引用的记录类型。
  if (const auto* rt = ty->getAs<clang::ReferenceType>())
    collectTypeDecls(rt->getPointeeType(), out, depth + 1);
  if (const auto* pt = ty->getAs<clang::PointerType>())
    collectTypeDecls(pt->getPointeeType(), out, depth + 1);
  if (const auto* ft = ty->getAs<clang::FunctionProtoType>()) {
    collectTypeDecls(ft->getReturnType(), out, depth + 1);
    for (clang::QualType p : ft->param_types()) collectTypeDecls(p, out, depth + 1);
  }
  if (const auto* pt = ty->getAs<clang::ParenType>()) collectTypeDecls(pt->getInnerType(), out, depth + 1);
  if (const auto* at = ty->getAs<clang::AttributedType>())
    collectTypeDecls(at->getModifiedType(), out, depth + 1);
  if (const auto* tst = ty->getAs<clang::TemplateSpecializationType>()) {
    if (const clang::TemplateDecl* td = tst->getTemplateName().getAsTemplateDecl()) out.push_back(td);
    for (const clang::TemplateArgument& arg : tst->template_arguments()) {
      if (arg.getKind() == clang::TemplateArgument::Type) {
        collectTypeDecls(arg.getAsType(), out, depth + 1);
      } else if (arg.getKind() == clang::TemplateArgument::Template) {
        if (const clang::TemplateDecl* atd = arg.getAsTemplate().getAsTemplateDecl())
          out.push_back(atd);
      }
    }
  }
}

// The "template <...>" keyword of a template declaration, when it has one.
inline clang::SourceLocation templateKeywordOf(const clang::Decl* d) {
  if (const auto* ftd = clang::dyn_cast<clang::FunctionTemplateDecl>(d))
    return ftd->getTemplateParameters()->getTemplateLoc();
  if (const auto* ctd = clang::dyn_cast<clang::ClassTemplateDecl>(d))
    return ctd->getTemplateParameters()->getTemplateLoc();
  if (const auto* vtd = clang::dyn_cast<clang::VarTemplateDecl>(d))
    return vtd->getTemplateParameters()->getTemplateLoc();
  if (const auto* tad = clang::dyn_cast<clang::TypeAliasTemplateDecl>(d))
    return tad->getTemplateParameters()->getTemplateLoc();
  return clang::SourceLocation();
}

}  // namespace algocopy
