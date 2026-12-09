#include <chrono>
#include <cstdlib>

#include "driver/expand.h"

#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ASTContext.h>
#include <algorithm>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/DiagnosticOptions.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Process.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "analysis/family.h"
#include "analysis/valid.h"
#include "driver/diagnostic.h"
#include "driver/pch.h"
#include "graph/graph.h"
#include "preproc/guards.h"
#include "preproc/recorder.h"
#include "render/render.h"
#include "vfs/filebytes.h"
#include "vfs/utf8path.h"

namespace {

using namespace clang;

namespace {
double acNow() {
  return std::chrono::duration<double, std::milli>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

struct DiagRecord {
  std::string text;
  std::string file;
  std::string message;
  unsigned line = 0;
  unsigned column = 0;
  bool is_error = false;
  bool is_note = false;
  bool is_system = false;
};

// 把 clang 诊断收集成带绝对路径的字符串。clang 在系统头内部报出的错误
// （通常是实例化失败）会被重新指到触发它的那行用户代码上：
// 那才是读者唯一能动手修改的位置。
class DiagnosticCollector : public DiagnosticConsumer {
 public:
  explicit DiagnosticCollector(std::vector<DiagRecord>& out) : out_(out) {}

  void HandleDiagnostic(DiagnosticsEngine::Level level, const Diagnostic& info) override {
    if (level < DiagnosticsEngine::Note) return;
    DiagRecord rec;
    llvm::SmallString<256> text;
    info.FormatDiagnostic(text);
    rec.message = std::string(text.str());
    rec.file = "<unknown>";
    if (info.hasSourceManager() && info.getLocation().isValid()) {
      const SourceManager& sm = info.getSourceManager();
      const SourceLocation loc = sm.getExpansionLoc(info.getLocation());
      if (const auto entry = sm.getFileEntryRefForID(sm.getFileID(loc)))
        rec.file = algocopy::normalizePath(std::string(entry->getName()));
      const auto presumed = sm.getPresumedLoc(loc);
      if (presumed.isValid()) { rec.line = presumed.getLine(); rec.column = presumed.getColumn(); }
      rec.is_system = sm.isInSystemHeader(loc);
    }
    rec.is_error = level >= DiagnosticsEngine::Error;
    rec.is_note = level < DiagnosticsEngine::Remark;
    out_.push_back(rec);
    if (rec.is_error) errors_ = true;
  }

  bool hadError() const { return errors_; }

 private:
  std::vector<DiagRecord>& out_;
  bool errors_ = false;
};

std::string baseName(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

// 把原始诊断转换成打印到 stderr 的那些行。指向系统头的诊断被挪到末尾，
// 并且当其后跟着一条用户侧的 note 时，会在用户自己的 file:line 上
// 合成一条孪生诊断。
void collectDiagnostics(const std::vector<DiagRecord>& records,
                        std::vector<std::string>& errors,
                        std::vector<std::string>& warnings) {
  std::vector<std::string> user_errors;
  std::vector<std::string> system_errors;
  std::vector<std::string> user_warnings;
  std::vector<std::string> system_warnings;
  for (size_t i = 0; i < records.size(); ++i) {
    const DiagRecord& rec = records[i];
    if (rec.is_note) continue;
    if (rec.is_error) {
      std::string line = algocopy::formatLocation(rec.file, rec.line, rec.column) +
                         ": error: " + rec.message;
      if (rec.is_system) {
        system_errors.push_back(line);
        for (size_t j = i + 1; j < records.size() && records[j].is_note; ++j) {
          const DiagRecord& note = records[j];
          if (note.is_system || note.file == "<unknown>") continue;
          const std::string twin =
              algocopy::formatLocation(note.file, note.line, note.column) +
              ": error: " + rec.message + " (in system header " +
              baseName(rec.file) + ":" + std::to_string(rec.line) + ")";
          if (std::find(user_errors.begin(), user_errors.end(), twin) == user_errors.end()) {
            user_errors.push_back(twin);
            // 这条 note 说明了是什么实例化了该系统模板；保留它，
            // 它点出的正是用户实际写下的那个构造。
            user_errors.push_back(algocopy::formatLocation(note.file, note.line, note.column) +
                                  ": note: " + note.message);
          }
          break;
        }
      } else {
        user_errors.push_back(line);
      }
    } else {
      const std::string line = algocopy::formatLocation(rec.file, rec.line, rec.column) +
                               ": warning: " + rec.message;
      if (rec.is_system) system_warnings.push_back(line);
      else user_warnings.push_back(line);
    }
  }
  errors.insert(errors.end(), user_errors.begin(), user_errors.end());
  errors.insert(errors.end(), system_errors.begin(), system_errors.end());
  warnings.insert(warnings.end(), user_warnings.begin(), user_warnings.end());
  warnings.insert(warnings.end(), system_warnings.begin(), system_warnings.end());
}
class ExpandAction;

class ExpandConsumer : public ASTConsumer {
 public:
  ExpandConsumer(ExpandAction& action, CompilerInstance& ci, algocopy::Recorder* rec,
                std::vector<std::string>* errors)
      : action_(action), ci_(ci), rec_(rec), errors_(errors) {}

  void HandleTranslationUnit(ASTContext& ctx) override;

 private:
  ExpandAction& action_;
  CompilerInstance& ci_;
  algocopy::Recorder* rec_;
  std::vector<std::string>* errors_;
};

class ExpandAction : public ASTFrontendAction {
 public:
  ExpandAction(std::string* code, std::vector<std::string>* errors,
               std::vector<std::string>* warnings, algocopy::ExpandStats* stats,
               std::vector<std::string> assumed, bool keep_conditions,
               const std::vector<std::string>* preentered,
               unsigned preentered_prefix, bool line_directives,
               std::vector<std::string> include_dirs)
      : code_(code), errors_(errors), warnings_(warnings), stats_(stats),
        assumed_(std::move(assumed)), keep_conditions_(keep_conditions),
        preentered_(preentered), preentered_prefix_(preentered_prefix),
        line_directives_(line_directives), include_dirs_(std::move(include_dirs)) {}

  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance& ci, StringRef file) override {
    (void)file;
    auto rec = std::make_unique<algocopy::Recorder>(ci.getSourceManager());
    rec->setPreprocessor(&ci.getPreprocessor());
    rec->setAssumedMacros(assumed_);
    algocopy::Recorder* raw = rec.get();
    ci.getPreprocessor().addPPCallbacks(std::move(rec));
    return std::make_unique<ExpandConsumer>(*this, ci, raw, errors_);
  }

  bool keepConditions() const { return keep_conditions_; }
  // 缓存的前缀已经打开过的头文件；没有 PCH 时为 nullptr。
  const std::vector<std::string>* preentered() const { return preentered_; }
  // 主文件开头那些已被前缀覆盖的 include 的字节长度。
  unsigned preenteredPrefix() const { return preentered_prefix_; }
  // 是否在展开结果里插入 #line（--line-directives）。
  bool lineDirectives() const { return line_directives_; }
  const std::vector<std::string>& includeDirs() const { return include_dirs_; }

  std::string* code_;
  std::vector<std::string>* errors_;
  std::vector<std::string>* warnings_ = nullptr;
  algocopy::ExpandStats* stats_ = nullptr;
  std::vector<std::string> assumed_;
  bool keep_conditions_ = false;
  const std::vector<std::string>* preentered_ = nullptr;
  unsigned preentered_prefix_ = 0;
  bool line_directives_ = false;
  std::vector<std::string> include_dirs_;
};

// 统计没能通过可达闭包的顶层用户声明数量，
// 好让 --verbose 报出一个有意义的数值。
class DropCounter : public RecursiveASTVisitor<DropCounter> {
 public:
  DropCounter(SourceManager& sm, const std::set<const Decl*>& valid)
      : sm_(sm), valid_(valid) {}

  bool VisitDecl(Decl* d) {
    if (!d || d->isImplicit()) return true;
    DeclContext* dc = d->getDeclContext();
    if (!dc) return true;
    if (!isa<TranslationUnitDecl>(dc) && !isa<NamespaceDecl>(dc) && !isa<LinkageSpecDecl>(dc))
      return true;
    const SourceLocation loc = sm_.getExpansionLoc(d->getBeginLoc());
    if (loc.isInvalid() || sm_.isInSystemHeader(loc) || sm_.isWrittenInScratchSpace(loc))
      return true;
    if (isa<UsingDirectiveDecl>(d) || isa<UsingDecl>(d) || isa<NamespaceAliasDecl>(d))
      return true;
    const Decl* root = algocopy::familyRoot(d);
    if (!root) return true;
    if (valid_.count(root)) {
      ++kept_;
    } else {
      ++dropped_;
    }
    return true;
  }

  unsigned dropped() const { return dropped_; }
  unsigned kept() const { return kept_; }

 private:
  SourceManager& sm_;
  const std::set<const Decl*>& valid_;
  unsigned dropped_ = 0;
  unsigned kept_ = 0;
};

void ExpandConsumer::HandleTranslationUnit(ASTContext& ctx) {
  SourceManager& sm = ctx.getSourceManager();
  (void)ci_;
  rec_->finalize();
  if (!action_.keepConditions() && action_.warnings_ != nullptr) {
    for (const std::string& warn : rec_->warnings()) action_.warnings_->push_back(warn);
  }
  if (!rec_->errors().empty()) {
    for (const std::string& err : rec_->errors()) errors_->push_back(err);
    return;
  }
  TranslationUnitDecl* tu = ctx.getTranslationUnitDecl();
  if (action_.keepConditions()) {
    algocopy::RenderInput raw;
    raw.sm = &sm;
    raw.ctx = &ctx;
    raw.tu = tu;
    raw.macros = &rec_->macros();
    raw.includes = &rec_->includes();
    raw.masks = &rec_->masks();
    raw.include_dirs = &action_.includeDirs();
    const FileID main_id = sm.getMainFileID();
    raw.main_fid = main_id.isInvalid() ? 0 : algocopy::Recorder::hashOf(main_id);
    *action_.code_ = algocopy::renderConcatTranslationUnit(raw);
    return;
  }
  const double tEntry = acNow();
  algocopy::GraphVisitor visitor(ctx, sm);
  visitor.TraverseDecl(tu);
  algocopy::ValidSet valid(visitor.edges(), tu, ctx);
  valid.run();
  const double tGraph = acNow();
  algocopy::RenderInput in;
  in.sm = &sm;
  in.ctx = &ctx;
  in.tu = tu;
  in.macros = &rec_->macros();
  in.includes = &rec_->includes();
  in.masks = &rec_->masks();
  in.pragmas = &rec_->pragmas();
  in.valid = &valid.decls();
  in.pendingSpecializations = &valid.pendingSpecializations();
  in.keptSpecializations = &valid.keptSpecializations();
  in.preentered = action_.preentered();
  in.prefix_end_offset = action_.preenteredPrefix();
  in.fids = &rec_->fileIds();
  in.line_directives = action_.lineDirectives();
  const FileID main_fid = sm.getMainFileID();
  in.main_fid = main_fid.isInvalid() ? 0 : algocopy::Recorder::hashOf(main_fid);
  if (action_.stats_ != nullptr) {
    std::set<std::string> user_files;
    std::vector<std::string> ordered_files;
    for (const algocopy::IncludeRecord& inc : rec_->includes()) {
      if (inc.system || inc.child_fid == 0 || inc.child_path.empty()) continue;
      if (user_files.insert(inc.child_path).second) ordered_files.push_back(inc.child_path);
    }
    action_.stats_->user_files = ordered_files;
    action_.stats_->included_files = static_cast<unsigned>(user_files.size());
    DropCounter counter(sm, valid.decls());
    counter.TraverseDecl(tu);
    action_.stats_->dropped_decls = counter.dropped();
    action_.stats_->kept_decls = counter.kept();
  }
  const double tRender0 = acNow();
  *action_.code_ = algocopy::renderTranslationUnit(in);
  if (std::getenv("AC_TIME"))
    std::fprintf(stderr, "AC_TIME graph+valid %.0f ms, render %.0f ms\n", tGraph - tEntry, acNow() - tRender0);
}

class ExpandFactory : public clang::tooling::FrontendActionFactory {
 public:
  ExpandFactory(std::string* code, std::vector<std::string>* errors,
                std::vector<std::string>* warnings, algocopy::ExpandStats* stats,
                std::vector<std::string> assumed, bool keep_conditions,
                const std::vector<std::string>* preentered,
                unsigned preentered_prefix, bool line_directives,
                std::vector<std::string> include_dirs)
      : code_(code), errors_(errors), warnings_(warnings), stats_(stats),
        assumed_(std::move(assumed)), keep_conditions_(keep_conditions),
        preentered_(preentered), preentered_prefix_(preentered_prefix),
        line_directives_(line_directives), include_dirs_(std::move(include_dirs)) {}

  std::unique_ptr<FrontendAction> create() override {
    return std::make_unique<ExpandAction>(code_, errors_, warnings_, stats_, assumed_,
                                          keep_conditions_, preentered_,
                                          preentered_prefix_, line_directives_, include_dirs_);
  }

 private:
  std::string* code_;
  std::vector<std::string>* errors_;
  std::vector<std::string>* warnings_;
  algocopy::ExpandStats* stats_;
  std::vector<std::string> assumed_;
  bool keep_conditions_ = false;
  const std::vector<std::string>* preentered_ = nullptr;
  unsigned preentered_prefix_ = 0;
  bool line_directives_ = false;
  std::vector<std::string> include_dirs_;
};

// 向 PATH 里的 g++ 询问它的 target triple，好让 libstdc++ 的头文件能被解析到。
// 探测要起一个子进程（Windows 上还要走一次命令行解析），--watch 会在同一进程里
// 反复展开，所以把结论按 PATH 缓存起来；PATH 一变就重新探测，免得用了别的 g++。
struct ToolchainProbe {
  std::string target;
  bool gpp_found = false;
};

const ToolchainProbe& probeToolchain() {
  static std::string cached_path;
  static ToolchainProbe cached;
  const char* path = std::getenv("PATH");
  const std::string path_now = path != nullptr ? path : "";
  if (cached_path != path_now) {
    cached_path = path_now;
    cached = ToolchainProbe();
    std::string out;
    // 先解析 g++ 的绝对路径再直接运行，只捕获它的标准输出，不再让 _popen 把
    // 命令字符串交给 cmd.exe/sh 二次解析。Windows 的 CreateProcess 不会自己搜
    // PATH，所以必须先 findProgramByName 解析成绝对路径。
    if (llvm::ErrorOr<std::string> program = llvm::sys::findProgramByName("g++")) {
      std::error_code ec;
      std::filesystem::path tmp = std::filesystem::temp_directory_path(ec);
      if (ec) tmp = std::filesystem::path(".");
      const std::u8string dump8 =
          (tmp / ("algocopy-gpp-" + std::to_string(llvm::sys::Process::getProcessId()) + ".txt"))
              .u8string();
      const std::string dump_path(reinterpret_cast<const char*>(dump8.data()), dump8.size());
      std::vector<llvm::StringRef> args;
      args.push_back(*program);
      args.push_back("-dumpmachine");
      std::vector<std::optional<llvm::StringRef>> redirects;
      redirects.push_back(std::nullopt);
      redirects.push_back(llvm::StringRef(dump_path));
      redirects.push_back(std::nullopt);
      std::string exec_error;
      bool failed = false;
      const int rc = llvm::sys::ExecuteAndWait(*program, args, std::nullopt, redirects, 0, 0,
                                               &exec_error, &failed);
      // 只有真正跑成功才算「找到可用的 g++」。findProgramByName 成功但执行失败时
      // （例如权限/装载问题），不能置 gpp_found，否则后面不会报「未找到 g++」的提示。
      if (!failed && rc == 0) {
        std::ifstream in(algocopy::pathOf(dump_path), std::ios::binary);
        if (in) {
          std::ostringstream ss;
          ss << in.rdbuf();
          out = ss.str();
        }
        cached.gpp_found = true;
      } else {
        out.clear();
      }
      std::error_code remove_ec;
      std::filesystem::remove(algocopy::pathOf(dump_path), remove_ec);
    }
    while (!out.empty() && (out.back() == 0x0A || out.back() == 0x0D || out.back() == ' '))
      out.pop_back();
    // GCC 报出来的是 ...-w64-mingw32；而 clang 要的是规范的 OS 部分。
    const std::string kMingw = "-w64-mingw32";
    if (out.size() > kMingw.size() &&
        out.compare(out.size() - kMingw.size(), kMingw.size(), kMingw) == 0)
      out = out.substr(0, out.size() - kMingw.size()) + "-w64-windows-gnu";
    if (out.empty()) {
      // PATH 里没有 g++：退到本构建所面向的工具链，
      // 这样在 Windows 上 libstdc++ 的头文件仍然能解析到。
#ifdef _WIN32
      out = "x86_64-w64-windows-gnu";
#endif
      cached.gpp_found = false;
    }
    cached.target = out;
  }
  return cached;
}

std::string detectTarget() {
  if (const char* forced = std::getenv("ALGOCOPY_TARGET")) {
    if (*forced != 0) return forced;
  }
  return probeToolchain().target;
}
std::string readFile(const std::string& path) {
  std::ifstream in(algocopy::pathOf(path), std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// 随可执行文件一起发布的运行时资源目录。
std::string resourceDir(const char* argv0) {
  const std::string exe = llvm::sys::fs::getMainExecutable(argv0, (void*)&resourceDir);
  if (exe.empty()) return std::string();
  llvm::SmallString<256> dir(exe);
  llvm::sys::path::remove_filename(dir);
  llvm::sys::path::append(dir, "clang-resource");
  if (llvm::sys::fs::is_directory(dir)) return std::string(dir);
#ifdef ALGOCOPY_RESOURCE_DIR
  if (llvm::sys::fs::is_directory(ALGOCOPY_RESOURCE_DIR)) return std::string(ALGOCOPY_RESOURCE_DIR);
#endif
  return std::string();
}

}  // namespace

namespace algocopy {

namespace {
// 是否需要自动补上默认的 -DONLINE_JUDGE：用户显式 -D/-U 了 ONLINE_JUDGE，或要求
// 关闭默认宏时都不再补。展开、普通 verify、隔离 verify 共用同一判断，避免宏集漂移。
bool needsDefaultOnlineJudge(const Options& opts) {
  if (opts.no_default_defines) return false;
  for (const std::string& def : opts.defines) {
    const size_t eq = def.find('=');
    if (def.substr(0, eq) == "ONLINE_JUDGE") return false;
  }
  for (const std::string& undef : opts.undefs)
    if (undef == "ONLINE_JUDGE") return false;
  return true;
}
}  // namespace

std::vector<std::string> userCompileArgs(const Options& opts) {
  std::vector<std::string> args;
  args.push_back("-std=" + opts.std_version);
  for (const std::string& dir : opts.include_dirs) args.push_back("-I" + dir);
  for (const std::string& def : opts.defines) args.push_back("-D" + def);
  for (const std::string& undef : opts.undefs) args.push_back("-U" + undef);
  // 条件编译所假定的宏集默认只有 ONLINE_JUDGE 一个；本机编译器的宏不继承。
  if (needsDefaultOnlineJudge(opts)) args.push_back("-DONLINE_JUDGE");
  return args;
}

ExpandResult expandTranslationUnit(const Options& opts, const char* argv0) {
  ExpandResult result;
  if (!opts.error.empty()) {
    result.errors.push_back(opts.error);
    return result;
  }
  if (opts.main_file.empty() && !opts.use_stdin) {
    result.errors.push_back("no input file");
    return result;
  }

  // `--watch` 在同一个进程里反复走这条路径，而下面两个缓存都是进程级的且永不失效：
  //   - FileStore 存文件字节，不清空的话第二次展开会复用第一轮的头文件内容；
  //   - 守卫缓存存「这个头有没有 #pragma once / #ifndef 守卫」，
  //     不清空的话把有守卫的头改成无守卫后，重复包含判断仍停在旧结论上。
  algocopy::FileStore::instance().clear();
  clearHeaderGuardCache();

  std::string main_path;
  std::string main_text;
  if (opts.use_stdin) {
    std::ostringstream ss;
    ss << std::cin.rdbuf();
    main_text = ss.str();
    main_path = normalizePath(opts.stdin_name.empty() ? "./stdin.cpp" : opts.stdin_name);
  } else {
    main_path = normalizePath(opts.main_file);
    main_text = readFile(main_path);
    if (main_text.empty() && !std::ifstream(algocopy::pathOf(main_path)).good()) {
      result.errors.push_back(formatLocation(main_path, 1, 1) +
                               ": error: cannot read input file");
      return result;
    }
  }

  std::vector<std::string> cmd;
  const std::string self = llvm::sys::fs::getMainExecutable(argv0, (void*)&expandTranslationUnit);
  cmd.push_back("--driver-mode=g++");
  std::string target = opts.target;
  if (target.empty()) {
    target = detectTarget();
    // 没有 g++ 时只能退到编译期固定三元组，此时通常找不到 libstdc++ 头；
    // 先给一条能自诊断的提示，免得用户对着 'vector' file not found 无从下手。
    const char* forced = std::getenv("ALGOCOPY_TARGET");
    const bool forced_env = forced != nullptr && *forced != 0;
    if (!forced_env && !probeToolchain().gpp_found) {
      result.warnings.push_back(
          "algocopy: warning: g++ not found in PATH; the target triple was guessed as " +
          target +
          " and libstdc++ headers may not be found (use --target=<triple> or "
          "ALGOCOPY_TARGET)");
    }
  }
  if (!target.empty()) cmd.push_back("--target=" + target);
  cmd.push_back("-fsyntax-only");
  const std::string rdir = resourceDir(argv0);
  if (!rdir.empty()) cmd.push_back("-resource-dir=" + rdir);
  for (const std::string& arg : userCompileArgs(opts)) cmd.push_back(arg);

  algocopy::FileStore::instance().put(main_path, main_text);

  std::vector<std::string> assumed;
  for (const std::string& entry : cmd) {
    if (entry.size() < 3) continue;
    if (entry.compare(0, 2, "-D") != 0 && entry.compare(0, 2, "-U") != 0) continue;
    std::string name = entry.substr(2);
    const size_t eq = name.find('=');
    if (eq != std::string::npos) name = name.substr(0, eq);
    assumed.push_back(name);
  }

  // 给开头那段系统 include 加预编译头，能把主要开销（解析 <bits/stdc++.h>）
  // 变成一次内存映射加载。
  const algocopy::PchPlan pch = algocopy::planPch(main_text, cmd);
  std::vector<std::string> cached_headers;
  if (pch.usable) cached_headers = algocopy::readEnteredFiles(pch.entered_path);

  const double tStart = acNow();
  std::vector<DiagRecord> records;
  DiagnosticCollector collector(records);
  std::vector<std::string> sources(1, main_path);
  std::string code;
  algocopy::ExpandStats stats;

  const auto runTool = [&](const std::vector<std::string>& run_cmd,
                           const std::vector<std::string>& preentered,
                           unsigned preentered_prefix) {
    clang::tooling::FixedCompilationDatabase db(".", run_cmd);
    clang::tooling::ClangTool tool(db, sources);
    tool.setPrintErrorMessage(false);
    tool.setDiagnosticConsumer(&collector);
    if (opts.use_stdin) tool.mapVirtualFile(main_path, main_text);
    ExpandFactory factory(&code, &result.errors, &result.warnings, &stats, assumed,
                          opts.keep_conditions, &preentered, preentered_prefix,
                          opts.line_directives, opts.include_dirs);
    (void)tool.run(&factory);
  };

  bool used_pch = false;
  if (pch.usable) {
    std::vector<std::string> with_pch = cmd;
    with_pch.push_back("-include-pch");
    with_pch.push_back(pch.pch_path);
    runTool(with_pch, cached_headers,
            static_cast<unsigned>(pch.prefix_text.size()));
    used_pch = true;
  } else {
    runTool(cmd, cached_headers, 0);
  }
  if (used_pch) {
    bool damaged = false;
    for (const DiagRecord& rec : records) {
      if (algocopy::looksLikePchDamage(rec.message)) damaged = true;
    }
    if (damaged) {
      // 这条缓存记录在当前配置下不可用：丢掉它，然后当作完全
      // 没有缓存一样重跑一次。
      algocopy::dropPch(pch);
      records.clear();
      result.errors.clear();
      result.warnings.clear();
      code.clear();
      stats = algocopy::ExpandStats();
      runTool(cmd, std::vector<std::string>(), 0);
    }
  }

  if (std::getenv("AC_TIME"))
    std::fprintf(stderr, "AC_TIME frontend %.0f ms\n", acNow() - tStart);
  // 我们自己报的包含环信息才有用；clang 那边只注意到嵌套深度。
  std::vector<DiagRecord> kept;
  for (const DiagRecord& rec : records)
    if (rec.message.find("#include nested too deeply") == std::string::npos)
      kept.push_back(rec);
  collectDiagnostics(kept, result.errors, result.warnings);
  if (!result.errors.empty()) return result;
  if (code.empty()) {
    result.errors.push_back(formatLocation(main_path, 1, 1) +
                             ": error: failed to analyze the translation unit");
    return result;
  }
  result.code = code;
  result.included_files = stats.included_files;
  result.dropped_decls = stats.dropped_decls;
  result.kept_decls = stats.kept_decls;
  // 主文件排在最前，随后是本次真正读进来的用户头文件；--watch 盯这批时间戳。
  result.files.clear();
  result.files.push_back(main_path);
  for (const std::string& file : stats.user_files)
    if (file != main_path) result.files.push_back(file);
  // 是否还要建缓存必须现查，不能用 planPch 的结论：那是在跑前端之前算的，
  // 而一次冷启动前端要 1.6s，这段时间里别的进程很可能已经建好了同一份 PCH。
  // 沿用旧结论会让每个进程依次抢锁、依次重建一遍。
  if (pch.buildable && !algocopy::pchIsAvailable(pch)) {
    // 为下一次运行填充缓存；编译放在分离的子进程里做，
    // 这样本次调用不会多出等待时间。
    if (algocopy::writePchPrefix(pch)) {
      const algocopy::PchSpawnResult spawn = algocopy::spawnPchBuild(pch, cmd, argv0);
      if (spawn == algocopy::PchSpawnResult::Failed) {
        // 只有「真的启动不了」才回退到同步构建。
        algocopy::runPchBuild(pch.job_path);
      }
    }
  }
  return result;
}

namespace {

// 拆出 --verify 要用的编译器命令；未显式指定时看环境变量，最后退到 PATH 里的 g++。
// Windows 的 CreateProcess 不会自己搜 PATH，所以要先用 findProgramByName 解析成绝对路径。
std::string verifyProgram(const Options& opts, bool* found) {
  std::string name = "g++";
  if (!opts.verify_command.empty()) {
    name = opts.verify_command;
  } else if (const char* env = std::getenv("ALGOCOPY_VERIFY_CMD")) {
    if (*env != 0) name = env;
  }
  llvm::ErrorOr<std::string> resolved = llvm::sys::findProgramByName(name);
  *found = static_cast<bool>(resolved);
  return *found ? *resolved : name;
}

std::string readAll(const std::string& path) {
  std::ifstream in(pathOf(path), std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// std::filesystem 在 C++20 下用 char8_t 表示路径文本，转回 UTF-8 的 std::string。
std::string toUtf8Path(const std::filesystem::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

// 编译器把临时文件路径写进诊断，用户看到会以为是自己的文件；统一换成 expanded.cpp。
void rewriteTempPath(std::string& text, const std::string& tmp_path) {
  size_t pos = 0;
  while ((pos = text.find(tmp_path, pos)) != std::string::npos) {
    text.replace(pos, tmp_path.size(), "expanded.cpp");
    pos += 12;
  }
}

}  // namespace

bool verifyExpandedCode(const Options& opts, const std::string& code,
                        std::vector<std::string>* errors, bool isolated) {
  bool found = false;
  const std::string program = verifyProgram(opts, &found);
  if (!found) {
    errors->push_back("algocopy: verify: cannot find '" + program +
                      "' on PATH (set --verify-cmd or ALGOCOPY_VERIFY_CMD)");
    return false;
  }
  std::error_code ec;
  std::filesystem::path dir = std::filesystem::temp_directory_path(ec);
  if (ec) dir = std::filesystem::path(".");
  const std::string stem =
      "algocopy-verify-" + std::to_string(llvm::sys::Process::getProcessId());
  const std::string src_path = toUtf8Path(dir / (stem + ".cpp"));
  const std::string log_path = toUtf8Path(dir / (stem + ".log"));
  {
    std::ofstream out(pathOf(src_path), std::ios::binary | std::ios::trunc);
    if (!out) {
      errors->push_back("algocopy: verify: cannot write a temporary file");
      return false;
    }
    out.write(code.data(), static_cast<std::streamsize>(code.size()));
  }

  std::vector<std::string> args;
  args.push_back(program);
  if (isolated) {
    // 隔离模式：只给 -std 与默认的 ONLINE_JUDGE，刻意不带任何 -I/-D/-U。
    // 这样残留的 #include "用户头" 会像在 OJ 上一样编译失败，真正验证自包含。
    args.push_back("-std=" + opts.std_version);
    if (needsDefaultOnlineJudge(opts)) args.push_back("-DONLINE_JUDGE");
  } else {
    // 与展开共用同一套用户侧参数（-std/-I/-D/-U/ONLINE_JUDGE）。少了它们，
    // 条件编译会按另一套宏求值：既可能误报（撞上没启用的 #error 分支），
    // 也可能漏检（真正要编译的那一支根本没被检查）。
    for (const std::string& arg : userCompileArgs(opts)) args.push_back(arg);
  }
  args.push_back("-fsyntax-only");
  args.push_back(src_path);
  std::vector<llvm::StringRef> refs;
  refs.reserve(args.size());
  for (const std::string& a : args) refs.push_back(a);
  std::vector<std::optional<llvm::StringRef>> redirects;
  redirects.push_back(std::nullopt);
  redirects.push_back(std::nullopt);
  redirects.push_back(llvm::StringRef(log_path));
  std::string exec_error;
  bool failed = false;
  const int rc = llvm::sys::ExecuteAndWait(program, refs, std::nullopt, redirects, 0, 0,
                                           &exec_error, &failed);
  std::string log = readAll(log_path);
  std::filesystem::remove(pathOf(src_path), ec);
  std::filesystem::remove(pathOf(log_path), ec);

  if (failed || rc < 0 || rc == -2) {
    errors->push_back("algocopy: verify: cannot run '" + program +
                      "' (set --verify-cmd or ALGOCOPY_VERIFY_CMD)");
    return false;
  }
  if (rc == 0) return true;
  rewriteTempPath(log, src_path);
  size_t pos = 0;
  unsigned reported = 0;
  while (pos <= log.size() && reported < 20) {
    const size_t nl = log.find('\n', pos);
    std::string line = log.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find(" error: ") != std::string::npos) {
      errors->push_back("algocopy: verify: " + line);
      ++reported;
    }
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  if (reported == 0)
    errors->push_back("algocopy: verify: '" + program +
                      "' rejected the expanded code (exit " + std::to_string(rc) + ")");
  return false;
}

}  // namespace algocopy
