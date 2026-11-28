#include "analysis/valid.h"

#include <clang/AST/Attr.h>
#include <llvm/ADT/StringRef.h>
#include <clang/AST/DeclCXX.h>

#include "analysis/family.h"

namespace algocopy {

using namespace clang;

ValidSet::ValidSet(const EdgeMap& edges, TranslationUnitDecl* tu, ASTContext& ctx)
    : edges_(edges), tu_(tu), ctx_(ctx) {}

bool ValidSet::isUserDecl(const Decl* d) const {
  if (!d) return false;
  const SourceLocation loc = ctx_.getSourceManager().getExpansionLoc(d->getBeginLoc());
  if (loc.isInvalid()) return false;
  return !ctx_.getSourceManager().isInSystemHeader(loc) && !ctx_.getSourceManager().isWrittenInScratchSpace(loc);
}

namespace {

bool hasAttrNamed(const Decl* d, StringRef needle) {
  for (const Attr* attr : d->attrs()) {
    if (attr == nullptr) continue;
    if (StringRef(attr->getSpelling()).contains(needle)) return true;
  }
  return false;
}

bool isTemplateFamilyMember(const TagDecl* tag) {
  if (!tag) return false;
  if (isa<ClassTemplateSpecializationDecl>(tag)) return true;
  if (const auto* record = dyn_cast<CXXRecordDecl>(tag))
    if (record->getDescribedClassTemplate()) return true;
  return false;
}

}  // namespace

void ValidSet::addRoots() { collectRoots(tu_); }

// Types, templates and objects with dynamic initialization survive even when
// nothing refers to them: the task requires classes and templates to be kept,
// and a global object's constructor may have side effects that cannot be
// proven absent by reachability alone.
void ValidSet::collectRoots(DeclContext* dc) {
  if (!dc) return;
  for (Decl* d : dc->decls()) {
    if (!d) continue;
    if (auto* nested = dyn_cast<DeclContext>(d)) {
      if (isa<TranslationUnitDecl>(d) || isa<NamespaceDecl>(d) || isa<LinkageSpecDecl>(d))
        collectRoots(nested);
    }
    if (!isUserDecl(d)) continue;
    if (auto* tag = dyn_cast<TagDecl>(d)) {
      // Template families are judged as a unit: a family stays only when one of
      // its members is referenced, so user specializations are not roots. The
      // exception is a user-written specialization of a library template, such
      // as `std::formatter<Point>`: its family lives in a system header and is
      // never referenced by user code, so the specialization must root itself.
      if (isTemplateFamilyMember(tag)) {
        const Decl* root = familyRoot(tag);
        if (root != nullptr && !isUserDecl(root)) push(tag);
        continue;
      }
      if (tag->isCompleteDefinition()) push(tag);
      continue;
    }
    // Likewise, a template is not a root: templates are kept through the
    // references recorded on their family (see familyRoot()).
    if (isa<ClassTemplateDecl>(d) || isa<FunctionTemplateDecl>(d) || isa<VarTemplateDecl>(d) ||
        isa<TypeAliasTemplateDecl>(d))
      continue;
    if (auto* vd = dyn_cast<VarDecl>(d)) {
      if (vd->getDeclContext() == dc && vd->hasGlobalStorage() &&
          (!vd->hasInit() || !vd->getInit()->isConstantInitializer(ctx_, false)))
        push(vd);
      continue;
    }
    if (const auto* fd = dyn_cast<FunctionDecl>(d)) {
      if (hasAttrNamed(fd, "maybe_unused") || hasAttrNamed(fd, "constructor") ||
          hasAttrNamed(fd, "destructor"))
        push(fd);
    }
  }
}

// A kept declaration keeps the record (or template family) that contains it:
// without this, `Box<char>::value()` would survive while `Box` itself is
// dropped, producing code that no longer compiles.
static const Decl* enclosingRecord(const Decl* d) {
  const DeclContext* dc = d->getDeclContext();
  const auto* parent = dyn_cast_or_null<Decl>(dc);
  if (!parent) return nullptr;
  if (isa<TagDecl>(parent) || isa<TemplateDecl>(parent)) return parent;
  return nullptr;
}

void ValidSet::push(const Decl* d) {
  if (!d) return;
  d = familyRoot(d);
  if (!d) return;
  if (valid_.insert(d).second) work_.push_back(d);
  if (const Decl* parent = enclosingRecord(d)) push(parent);
}

void ValidSet::run() {
  if (!tu_) return;
  for (Decl* d : tu_->decls()) {
    const auto* fd = dyn_cast<FunctionDecl>(d);
    if (fd && fd->isMain()) push(fd);
  }
  addRoots();
  while (!work_.empty()) {
    const Decl* d = work_.back();
    work_.pop_back();
    const auto it = edges_.find(d);
    if (it == edges_.end()) continue;
    for (const Decl* next : it->second) push(next);
  }
}

}  // namespace algocopy
