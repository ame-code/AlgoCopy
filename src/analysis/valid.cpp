#include "analysis/valid.h"

#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/TemplateBase.h>
#include <llvm/ADT/StringRef.h>

#include <vector>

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

// 收集一个模板实参所「适配」的声明：实参里的类型、模板与声明。
void collectAdaptedDecls(const TemplateArgument& arg, std::vector<const Decl*>& out) {
  switch (arg.getKind()) {
    case TemplateArgument::Type:
      collectTypeDecls(arg.getAsType(), out);
      return;
    case TemplateArgument::Declaration:
      if (const Decl* d = arg.getAsDecl()) out.push_back(d);
      return;
    case TemplateArgument::Template:
    case TemplateArgument::TemplateExpansion:
      if (const TemplateDecl* td = arg.getAsTemplateOrTemplatePattern().getAsTemplateDecl())
        out.push_back(td);
      return;
    case TemplateArgument::Pack:
      for (const TemplateArgument& inner : arg.pack_elements()) collectAdaptedDecls(inner, out);
      return;
    default:
      return;
  }
}

}  // namespace

void ValidSet::addRoots() { collectRoots(tu_); }

// 根集合只有三类：main 本身、带 maybe_unused/constructor/destructor 的函数，以及可能
// 带副作用的全局对象。类型、模板、typedef 都不是根——它们只在被引用时才存活，由引用边
// 决定（见 push()）。
//
// 全局对象之所以成根：它的构造函数可能有编译期无法证明不存在的副作用，仅靠可达性判断
// 会把它错误裁掉。反之，`constexpr int N = 10;` 这类纯常量初始化没有副作用，可以随引用
// 一起消失。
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
      // 模板家族按整体判定：家族中任一成员被引用才整体保留，所以用户特化本身不是根。
      // 唯一例外是用户为库模板写的特化（家族根位于系统头，例如
      // `std::formatter<Point>`）：那个家族根永远不会被用户代码引用，只能由特化自己
      // 争取存活。但不能无条件把它当成根——否则特化会把它所适配的类型（例如没人使用的
      // `reed::tuple`）一并强行留在输出里。这里先登记，等闭包算出适配类型是否存活
      // 后再逐个判定（见 run()）。
      if (isTemplateFamilyMember(tag)) {
        const Decl* root = familyRoot(tag);
        if (root != nullptr && !isUserDecl(root)) {
          if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(tag))
            pending_.insert(spec->getCanonicalDecl());
        }
        continue;
      }
      // 普通类型定义不是根：类、结构体、union、enum 只要没人引用，就和它的成员一起裁掉。
      // 早先这里无条件 `push(tag)`，导致头文件里每个类型都被强行留在展开结果里。
      continue;
    }
    // 推导指引（`Box(const char*) -> Box<std::string>;`）在 AST 里是独立的声明，既不是
    // 模板也不是普通函数，必须显式登记：它决定了 `Box b("...")` 推成哪个类型。这里
    // 先挂起，等闭包算出它所服务的类模板是否存活后再决定（见 run()）。
    if (const auto* dg = dyn_cast<CXXDeductionGuideDecl>(d)) {
      if (!dg->isImplicit()) pending_.insert(dg->getCanonicalDecl());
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

void ValidSet::drain() {
  while (!work_.empty()) {
    const Decl* d = work_.back();
    work_.pop_back();
    const auto it = edges_.find(d);
    if (it == edges_.end()) continue;
    for (const Decl* next : it->second) push(next);
  }
}

// 特化所适配的用户声明是否真的存活。只有适配的东西被保留时，这个特化才有存在意义；
// 否则它只是「为一个没人用的类型写的适配器」，应当随该类型一起裁掉。
bool ValidSet::adaptsLiveDecl(const ClassTemplateSpecializationDecl* spec) const {
  if (!spec) return false;
  std::vector<const Decl*> adapted;
  for (const TemplateArgument& arg : spec->getTemplateArgs().asArray())
    collectAdaptedDecls(arg, adapted);
  // 实参里没有任何声明（例如只针对内建类型写的特化）时无法用存活与否判断，按保守处理保留。
  if (adapted.empty()) return true;
  for (const Decl* d : adapted) {
    if (!d) continue;
    if (const Decl* root = familyRoot(d))
      if (valid_.count(root) != 0) return true;
  }
  return false;
}

void ValidSet::run() {
  if (!tu_) return;
  for (Decl* d : tu_->decls()) {
    const auto* fd = dyn_cast<FunctionDecl>(d);
    if (fd && fd->isMain()) push(fd);
  }
  addRoots();
  drain();
  // 用户为库模板写的特化逐个判定：保留时以其家族根为节点接入闭包（引用边都挂在家族根
  // 名下），闭包可能因此让更多声明存活，所以要迭代到不动点。
  bool changed = true;
  while (changed) {
    changed = false;
    for (const Decl* decl : pending_) {
      // 推导指引：只有它所服务的类模板家族存活时才需要输出。
      if (const auto* guide = dyn_cast_or_null<CXXDeductionGuideDecl>(decl)) {
        if (specs_.count(guide) != 0) continue;
        const TemplateDecl* tmpl = guide->getDeducedTemplate();
        if (tmpl == nullptr) continue;
        const Decl* deduced = familyRoot(tmpl);
        if (deduced == nullptr || valid_.count(deduced) == 0) continue;
        specs_.insert(guide);
        push(deduced);
        // 指引本身也要进入保留集合：它的家族根就是它自己。
        push(guide);
        drain();
        changed = true;
        continue;
      }
      const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(decl);
      if (spec == nullptr) continue;
      const Decl* canon = spec->getCanonicalDecl();
      if (specs_.count(canon) != 0) continue;
      const Decl* root = familyRoot(spec);
      // 用户代码直接引用了这个库模板家族（例如显式写出了 std::tuple_size<...>）：家族已经
      // 存活，特化作为家族成员理应一起输出。
      const bool familyLive = root != nullptr && valid_.count(root) != 0;
      if (!familyLive && !adaptsLiveDecl(spec)) continue;
      specs_.insert(canon);
      push(root);
      drain();
      changed = true;
    }
  }
}

}  // namespace algocopy
