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

// Collects clang diagnostics as absolute-path strings.  Errors that clang
// reports inside a system header (usually a failed instantiation) are
// re-pointed at the user line that triggered them: that is the only location
// the reader can act on.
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

// Turns raw diagnostics into the lines printed on stderr.  Diagnostics that
// point into a system header are moved to the end and, when a user note follows
// them, get a synthesized twin at the user's own file:line.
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
            // The note says what instantiates the system template; keep it, it
            // names the construct the user actually wrote.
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
               unsigned preentered_prefix)
      : code_(code), errors_(errors), warnings_(warnings), stats_(stats),
        assumed_(std::move(assumed)), keep_conditions_(keep_conditions),
        preentered_(preentered), preentered_prefix_(preentered_prefix) {}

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
  // Headers the cached prefix already opened, or nullptr without a PCH.
  const std::vector<std::string>* preentered() const { return preentered_; }
  // Byte length of the main file's leading includes the prefix already covers.
  unsigned preenteredPrefix() const { return preentered_prefix_; }

  std::string* code_;
  std::vector<std::string>* errors_;
  std::vector<std::string>* warnings_ = nullptr;
  algocopy::ExpandStats* stats_ = nullptr;
  std::vector<std::string> assumed_;
  bool keep_conditions_ = false;
  const std::vector<std::string>* preentered_ = nullptr;
  unsigned preentered_prefix_ = 0;
};

// Counts top-level user declarations that did not survive the closure so that
// --verbose can report a meaningful number.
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
  const FileID main_fid = sm.getMainFileID();
  in.main_fid = main_fid.isInvalid() ? 0 : algocopy::Recorder::hashOf(main_fid);
  if (action_.stats_ != nullptr) {
    std::set<std::string> user_files;
    for (const algocopy::IncludeRecord& inc : rec_->includes()) {
      if (inc.system || inc.child_fid == 0 || inc.child_path.empty()) continue;
      user_files.insert(inc.child_path);
    }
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
                unsigned preentered_prefix)
      : code_(code), errors_(errors), warnings_(warnings), stats_(stats),
        assumed_(std::move(assumed)), keep_conditions_(keep_conditions),
        preentered_(preentered), preentered_prefix_(preentered_prefix) {}

  std::unique_ptr<FrontendAction> create() override {
    return std::make_unique<ExpandAction>(code_, errors_, warnings_, stats_, assumed_,
                                          keep_conditions_, preentered_,
                                          preentered_prefix_);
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
};

// Asks the g++ in PATH for its target triple so libstdc++ headers resolve.
std::string detectTarget() {
  if (const char* forced = std::getenv("ALGOCOPY_TARGET")) {
    if (*forced != 0) return forced;
  }
  std::string out;
#ifdef _WIN32
  FILE* pipe = _popen("g++ -dumpmachine 2>NUL", "r");
#else
  FILE* pipe = popen("g++ -dumpmachine 2>/dev/null", "r");
#endif
  if (!pipe) return out;
  char buf[256];
  while (std::fgets(buf, sizeof(buf), pipe) != nullptr) out += buf;
#ifdef _WIN32
  _pclose(pipe);
#else
  pclose(pipe);
#endif
  while (!out.empty() && (out.back() == 0x0A || out.back() == 0x0D || out.back() == ' ')) out.pop_back();
  // GCC reports ...-w64-mingw32; clang wants the canonical OS part.
  const std::string kMingw = "-w64-mingw32";
  if (out.size() > kMingw.size() && out.compare(out.size() - kMingw.size(), kMingw.size(), kMingw) == 0)
    out = out.substr(0, out.size() - kMingw.size()) + "-w64-windows-gnu";
  if (out.empty()) {
    // No g++ in PATH: fall back to the toolchain this build targets so that
    // libstdc++ headers still resolve on Windows.
#ifdef _WIN32
    out = "x86_64-w64-windows-gnu";
#endif
  }
  return out;
}
std::string readFile(const std::string& path) {
  std::ifstream in(algocopy::pathOf(path), std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// Runtime resource directory shipped next to the executable.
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
    if (!forced_env && !llvm::sys::findProgramByName("g++")) {
      result.warnings.push_back(
          "algocopy: warning: g++ not found in PATH; the target triple was guessed as " +
          target +
          " and libstdc++ headers may not be found (use --target=<triple> or "
          "ALGOCOPY_TARGET)");
    }
  }
  if (!target.empty()) cmd.push_back("--target=" + target);
  cmd.push_back("-std=" + opts.std_version);
  cmd.push_back("-fsyntax-only");
  const std::string rdir = resourceDir(argv0);
  if (!rdir.empty()) cmd.push_back("-resource-dir=" + rdir);
  for (const std::string& dir : opts.include_dirs) cmd.push_back("-I" + dir);
  for (const std::string& def : opts.defines) cmd.push_back("-D" + def);
  for (const std::string& undef : opts.undefs) cmd.push_back("-U" + undef);
  // The assumed macro set for conditionals defaults to ONLINE_JUDGE alone;
  // local compiler defines are deliberately not inherited.
  bool defines_default = false;
  bool undefines_default = false;
  for (const std::string& def : opts.defines) {
    const size_t eq = def.find('=');
    if (def.substr(0, eq) == "ONLINE_JUDGE") defines_default = true;
  }
  for (const std::string& undef : opts.undefs) {
    if (undef == "ONLINE_JUDGE") undefines_default = true;
  }
  if (!opts.no_default_defines && !defines_default && !undefines_default)
    cmd.push_back("-DONLINE_JUDGE");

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

  // A precompiled header of the leading system includes turns the dominant cost
  // (parsing <bits/stdc++.h>) into a memory-mapped load.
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
                          opts.keep_conditions, &preentered, preentered_prefix);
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
      // The entry is unusable for this configuration: drop it and redo the run
      // exactly as if no cache existed.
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
  // Our own cycle report is the useful one; clang only notices the depth.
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
  if (pch.buildable) {
    // Fill the cache for the next run; the compile happens in a detached child
    // so this invocation keeps its latency.
    if (algocopy::writePchPrefix(pch)) {
      if (!algocopy::spawnPchBuild(pch, cmd, argv0)) {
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
                        std::vector<std::string>* errors) {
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
  args.push_back("-std=" + opts.std_version);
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
