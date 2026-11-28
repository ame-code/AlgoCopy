#include "driver/pch.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "vfs/filebytes.h"

#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/Version.h>
#include <clang/Frontend/FrontendActions.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Program.h>
#include "vfs/utf8path.h"

namespace algocopy {
namespace {

std::string trimChars(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
  return s.substr(b, e - b);
}

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// "#include <vector>" (optionally spaced) but not the quoted form: user headers
// stay out of the prefix because their content must be rendered by us.
bool isAngledInclude(const std::string& line) {
  if (line.empty() || line[0] != '#') return false;
  size_t i = 1;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  if (line.compare(i, 7, "include") != 0) return false;
  i += 7;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  return i < line.size() && line[i] == '<';
}

std::string hex64(uint64_t v) {
  static const char* digits = "0123456789abcdef";
  std::string out(16, '0');
  for (int i = 15; i >= 0; --i) {
    out[static_cast<size_t>(i)] = digits[v & 0xF];
    v >>= 4;
  }
  return out;
}

uint64_t fnv1a(const std::string& text) {
  uint64_t h = 1469598103934665603ULL;
  for (const char c : text) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  return h;
}

std::string cacheDir() {
  std::string base;
#ifdef _WIN32
  if (const char* local = std::getenv("LOCALAPPDATA")) base = local;
#else
  if (const char* home = std::getenv("HOME")) base = std::string(home) + "/.cache";
#endif
  std::error_code ec;
  std::filesystem::path dir;
  if (!base.empty()) {
    dir = std::filesystem::u8path(base) / "AlgoCopy" / "pch";
  } else {
    dir = std::filesystem::temp_directory_path(ec) / "algocopy-pch";
    ec.clear();
  }
  std::filesystem::create_directories(dir, ec);
  if (!std::filesystem::is_directory(dir, ec)) return std::string();
  const std::u8string u8 = dir.generic_u8string();
  std::string out(reinterpret_cast<const char*>(u8.data()), u8.size());
  while (out.size() > 1 && out.back() == '/') out.pop_back();
  return out;
}

// GeneratePCHAction honours FrontendOpts.OutputFile; the tooling layer drops
// "-o" from the command line, so the output path is set on the invocation
// instead. Without it the PCH would land on stdout.
// Collects every file the prefix opens: those headers are already loaded when a
// later run loads the PCH, so their include lines must be treated as repeats.
class EnterCollector : public clang::PPCallbacks {
 public:
  EnterCollector(clang::SourceManager& sm, std::set<std::string>* out)
      : sm_(sm), out_(out) {}

  void FileChanged(clang::SourceLocation loc, FileChangeReason reason,
                   clang::SrcMgr::CharacteristicKind kind,
                   clang::FileID prev) override {
    (void)kind;
    (void)prev;
    if (reason != clang::PPCallbacks::EnterFile) return;
    if (const auto entry = sm_.getFileEntryRefForID(sm_.getFileID(loc)))
      out_->insert(normalizePath(std::string(entry->getName())));
  }

 private:
  clang::SourceManager& sm_;
  std::set<std::string>* out_;
};

class PchAction : public clang::GeneratePCHAction {
 public:
  PchAction(std::string out, std::set<std::string>* entered)
      : out_(std::move(out)), entered_(entered) {}

  bool BeginSourceFileAction(clang::CompilerInstance& ci) override {
    ci.getFrontendOpts().OutputFile = out_;
    return clang::GeneratePCHAction::BeginSourceFileAction(ci);
  }

  void ExecuteAction() override {
    if (entered_ != nullptr) {
      clang::CompilerInstance& ci = getCompilerInstance();
      ci.getPreprocessor().addPPCallbacks(
          std::make_unique<EnterCollector>(ci.getSourceManager(), entered_));
    }
    clang::GeneratePCHAction::ExecuteAction();
  }

 private:
  std::string out_;
  std::set<std::string>* entered_ = nullptr;
};

class PchActionFactory : public clang::tooling::FrontendActionFactory {
 public:
  PchActionFactory(std::string out, std::set<std::string>* entered)
      : out_(std::move(out)), entered_(entered) {}

  std::unique_ptr<clang::FrontendAction> create() override {
    return std::make_unique<PchAction>(out_, entered_);
  }

 private:
  std::string out_;
  std::set<std::string>* entered_;
};

// Collects the errors that made PCH generation fail; they end up in the .fail
// file so a broken cache can be diagnosed without a debug build.
class SilentDiag : public clang::DiagnosticConsumer {
 public:
  void HandleDiagnostic(clang::DiagnosticsEngine::Level level,
                        const clang::Diagnostic& info) override {
    if (level < clang::DiagnosticsEngine::Error) return;
    llvm::SmallString<256> text;
    info.FormatDiagnostic(text);
    if (log_.size() < 4000) {
      log_ += text.str().str();
      log_ += '\n';
    }
  }
  const std::string& log() const { return log_; }

 private:
  std::string log_;
};

bool fileExists(const std::string& path) {
  return !path.empty() && llvm::sys::fs::exists(path);
}

void removeFile(const std::string& path) {
  if (!path.empty()) llvm::sys::fs::remove(path);
}

// Keeps the cache small: three entries cover the usual (debug/OJ, c++17/23)
// combinations without letting 30MB files accumulate.
void pruneCache(const std::string& dir, const std::string& keep) {
  std::error_code ec;
  std::vector<std::pair<std::filesystem::file_time_type, std::string>> entries;
  std::filesystem::directory_iterator it(dir, ec);
  if (ec) return;
  for (const auto& entry : it) {
    const std::string name = entry.path().filename().string();
    if (entry.path().extension() != ".pch") continue;
    if (entry.path().stem().string() == keep) continue;
    std::error_code tec;
    const auto when = std::filesystem::last_write_time(entry.path(), tec);
    if (tec) continue;
    entries.emplace_back(when, entry.path().string());
  }
  if (entries.size() < 2) return;
  std::sort(entries.begin(), entries.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });
  for (size_t i = 1; i < entries.size(); ++i) {
    const std::string pch = entries[i].second;
    llvm::sys::fs::remove(pch);
    const std::string stem = pch.substr(0, pch.size() - 4);
    llvm::sys::fs::remove(stem + ".h");
    llvm::sys::fs::remove(stem + ".entered");
  }
}

}  // namespace

std::string leadingSystemIncludes(const std::string& text) {
  std::string out;
  size_t pos = 0;
  while (pos < text.size()) {
    const size_t nl = text.find('\n', pos);
    const std::string raw = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    const std::string line = trimChars(raw);
    if (line.empty() || startsWith(line, "//")) {
      // Leading comments and blank lines carry no preprocessor state.
    } else if (isAngledInclude(line)) {
      out += line;
      out += '\n';
    } else {
      break;
    }
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  return out;
}

PchPlan planPch(const std::string& main_text, const std::vector<std::string>& cmd) {
  PchPlan plan;
  plan.prefix_text = leadingSystemIncludes(main_text);
  if (plan.prefix_text.empty()) return plan;
  if (std::getenv("ALGOCOPY_NO_PCH") != nullptr) {
    plan.prefix_text.clear();
    return plan;
  }
  plan.cache_dir = cacheDir();
  if (plan.cache_dir.empty()) return plan;
  std::string material = clang::getClangFullVersion();
  for (const std::string& part : cmd) {
    material += '\x1f';
    material += part;
  }
  material += '\x1e';
  material += plan.prefix_text;
  plan.key = hex64(fnv1a(material));
  plan.prefix_path = plan.cache_dir + "/" + plan.key + ".h";
  plan.pch_path = plan.cache_dir + "/" + plan.key + ".pch";
  plan.job_path = plan.cache_dir + "/" + plan.key + ".job";
  plan.entered_path = plan.cache_dir + "/" + plan.key + ".entered";
  plan.usable = fileExists(plan.pch_path);
  plan.buildable = !plan.usable && !fileExists(plan.cache_dir + "/" + plan.key + ".fail");
  return plan;
}

bool writePchPrefix(const PchPlan& plan) {
  std::ofstream out(algocopy::pathOf(plan.prefix_path), std::ios::binary);
  if (!out) return false;
  out.write(plan.prefix_text.data(), static_cast<std::streamsize>(plan.prefix_text.size()));
  return out.good();
}

bool writeEnteredFiles(const std::string& path, const std::vector<std::string>& files) {
  std::ofstream out(algocopy::pathOf(path), std::ios::binary);
  if (!out) return false;
  for (const std::string& file : files) out << file << '\n';
  return out.good();
}

std::vector<std::string> readEnteredFiles(const std::string& path) {
  std::vector<std::string> out;
  std::ifstream in(algocopy::pathOf(path), std::ios::binary);
  if (!in) return out;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) out.push_back(line);
  }
  return out;
}

bool spawnPchBuild(const PchPlan& plan, const std::vector<std::string>& cmd,
                   const char* argv0) {
  {
    std::ofstream job(algocopy::pathOf(plan.job_path), std::ios::binary | std::ios::trunc);
    if (!job) return false;
    job << "OUT\t" << plan.pch_path << '\n';
    job << "PREFIX\t" << plan.prefix_path << '\n';
    for (const std::string& arg : cmd) job << "ARG\t" << arg << '\n';
  }
  const std::string self =
      llvm::sys::fs::getMainExecutable(argv0, (void*)&spawnPchBuild);
  if (self.empty()) return false;
  const std::string arg_build = "--pch-build";
#ifdef _WIN32
  const std::string nul = "NUL";
#else
  const std::string nul = "/dev/null";
#endif
  std::vector<llvm::StringRef> args;
  args.push_back(self);
  args.push_back(arg_build);
  args.push_back(plan.job_path);
  std::vector<std::optional<llvm::StringRef>> redirects;
  redirects.push_back(std::nullopt);
  redirects.push_back(llvm::StringRef(nul));
  redirects.push_back(llvm::StringRef(nul));
  std::string err;
  bool failed = false;
  llvm::sys::ExecuteNoWait(self, args, std::nullopt, redirects, 0, &err, &failed, nullptr,
                           true);
  return !failed;
}

int runPchBuild(const std::string& job_path) {
  std::string out_path;
  std::string prefix_path;
  std::vector<std::string> args;
  {
    std::ifstream job(algocopy::pathOf(job_path), std::ios::binary);
    if (!job) return 1;
    std::string line;
    while (std::getline(job, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (startsWith(line, "OUT\t")) {
        out_path = line.substr(4);
      } else if (startsWith(line, "PREFIX\t")) {
        prefix_path = line.substr(7);
      } else if (startsWith(line, "ARG\t")) {
        args.push_back(line.substr(4));
      }
    }
  }
  if (out_path.empty() || prefix_path.empty() || !fileExists(prefix_path)) {
    removeFile(job_path);
    return 1;
  }
  std::vector<std::string> cmd;
  for (std::string arg : args) {
    // The parent ran with -fsyntax-only; the PCH has to actually be written.
    if (arg == "-fsyntax-only") continue;
    cmd.push_back(arg);
  }
  cmd.push_back("-x");
  cmd.push_back("c++-header");
  const std::string tmp = out_path + ".tmp";
  removeFile(tmp);
  cmd.push_back("-o");
  cmd.push_back(tmp);

  bool ok = false;
  std::set<std::string> entered;
  SilentDiag quiet;
  if (std::getenv("AC_PCH_DEBUG")) {
    std::fprintf(stderr, "PCH_JOB out=%s\n  prefix=%s\n", out_path.c_str(), prefix_path.c_str());
    for (const std::string& arg : cmd) std::fprintf(stderr, "  arg %s\n", arg.c_str());
  }
  {
    clang::tooling::FixedCompilationDatabase db(".", cmd);
    std::vector<std::string> sources(1, prefix_path);
    clang::tooling::ClangTool tool(db, sources);
    tool.setPrintErrorMessage(false);
    tool.setDiagnosticConsumer(&quiet);
    PchActionFactory factory(tmp, &entered);
    ok = tool.run(&factory) == 0 && fileExists(tmp);
  }
  if (ok) {
    const std::string entered_path = out_path.substr(0, out_path.size() - 4) + ".entered";
    writeEnteredFiles(entered_path, std::vector<std::string>(entered.begin(), entered.end()));
    llvm::sys::fs::remove(out_path);
    ok = !llvm::sys::fs::rename(tmp, out_path);
    if (ok) pruneCache(std::filesystem::path(out_path).parent_path().string(),
                       std::filesystem::path(out_path).stem().string());
  }
  if (!ok) {
    removeFile(tmp);
    std::string fail = out_path.substr(0, out_path.size() - 4) + ".fail";
    std::ofstream marker(algocopy::pathOf(fail), std::ios::binary);
    marker << (quiet.log().empty() ? "no diagnostics" : quiet.log());
  }
  if (!std::getenv("AC_PCH_DEBUG")) removeFile(job_path);
  return ok ? 0 : 1;
}

void dropPch(const PchPlan& plan) {
  removeFile(plan.pch_path);
  removeFile(plan.prefix_path);
  removeFile(plan.entered_path);
  removeFile(plan.job_path);
}

bool looksLikePchDamage(const std::string& message) {
  return message.find("PCH") != std::string::npos ||
         message.find("precompiled header") != std::string::npos ||
         message.find("AST file") != std::string::npos;
}

}  // namespace algocopy
