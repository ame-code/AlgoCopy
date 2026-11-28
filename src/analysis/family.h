#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>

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
