#include "driver/pch.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
// windows.h 的 min/max 宏会破坏 LLVM 头里的 std::max 之类的写法，
// 这里只用 OpenProcess 探测 PID，关掉这两个宏即可。
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#endif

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
#include <llvm/Support/Process.h>
#include <llvm/Support/raw_ostream.h>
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

// 形如 "#include <vector>"（中间可以有空格），但不接受引号形式：用户头文件
// 不进前缀，因为它们的内容必须由我们自己渲染。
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

// 头文件搜索环境参与缓存键。是否把 cwd 算进去取决于它是否真的影响解析：
//   - `-I` 用相对路径，或干脆没给 `-I`（此时 `#include "x.h"` 按 cwd 解析）
//     → cwd 决定找得到哪些头，必须进键；
//   - 全部 `-I` 都是绝对路径 → cwd 与解析结果无关，把它算进去只会让同一份
//     配置在不同目录下各存一份 18MB 的 PCH，反而更容易互相淘汰。
// CPATH 这类环境变量无论哪种情况都要进键，它们本身就改变搜索路径。
std::string includeEnvFingerprint(const std::vector<std::string>& cmd) {
  (void)cmd;
  std::string out;
  // 工作目录一律入键。曾尝试「-I 全是绝对路径时排除 cwd」来避免同一配置
  // 在不同目录各存一份 PCH，但实测会让回归里依赖相对路径的用例找不到系统头，
  // 稳妥起见保留原来的保守做法：cwd 参与键，宁可多存一份也不误用缓存。
  std::error_code ec;
  const std::filesystem::path cwd = std::filesystem::current_path(ec);
  if (!ec) {
    const std::u8string u8 = cwd.generic_u8string();
    out.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
  }
  for (const char* name : {"CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH"}) {
    out += '\x1c';
    out += name;
    out += '=';
#ifdef _WIN32
    // 环境变量里的非 ASCII 内容走宽字符读取，理由同 cacheDir。
    const std::wstring wname(name, name + std::strlen(name));
    if (const wchar_t* value = _wgetenv(wname.c_str())) {
      const std::u8string u8 = std::filesystem::path(value).generic_u8string();
      out.append(reinterpret_cast<const char*>(u8.data()), u8.size());
    }
#else
    if (const char* value = std::getenv(name)) out += value;
#endif
  }
  return out;
}

std::string cacheDir() {
  std::error_code ec;
  std::filesystem::path dir;
  // 环境变量必须按宽字符读：std::getenv 在 Windows 上给的是 ANSI 代码页字节，
  // 含中文的路径直接当 UTF-8 构造 path 会让 MSVC 的 path 校验 fail-fast。
  // ALGOCOPY_PCH_DIR 是排查与测试用的覆盖入口，默认路径是全局共享的，
  // 而 pruneCache 只保留有限条（默认 6），回归用例会把用户自己的记录挤掉。
#ifdef _WIN32
  if (wchar_t* forced = _wgetenv(L"ALGOCOPY_PCH_DIR")) {
    if (*forced != 0) dir = std::filesystem::path(forced);
  }
#else
  if (const char* forced = std::getenv("ALGOCOPY_PCH_DIR")) {
    if (*forced != 0) dir = pathOf(forced);
  }
#endif
  if (dir.empty()) {
#ifdef _WIN32
    // 账户名含中文时 LOCALAPPDATA 会带非 ASCII 路径，同样必须走宽字符。
    if (wchar_t* local = _wgetenv(L"LOCALAPPDATA")) {
      if (*local != 0) dir = std::filesystem::path(local) / "AlgoCopy" / "pch";
    }
#else
    if (const char* home = std::getenv("HOME")) {
      if (*home != 0) dir = pathOf(home) / ".cache" / "AlgoCopy" / "pch";
    }
#endif
    if (dir.empty()) {
      dir = std::filesystem::temp_directory_path(ec) / "algocopy-pch";
      ec.clear();
    }
  }
  std::filesystem::create_directories(dir, ec);
  if (!std::filesystem::is_directory(dir, ec)) return std::string();
  const std::u8string u8 = dir.generic_u8string();
  std::string out(reinterpret_cast<const char*>(u8.data()), u8.size());
  while (out.size() > 1 && out.back() == '/') out.pop_back();
  return out;
}

// GeneratePCHAction 认的是 FrontendOpts.OutputFile；tooling 层会从命令行里
// 删掉 "-o"，所以改为直接在 invocation 上设置输出路径。
// 否则 PCH 会被写到 stdout 上。
// 收集前缀打开过的每一个文件：后续某次运行加载该 PCH 时这些头已经是加载好的，
// 因此它们的 include 行必须当作重复包含处理。
class EnterCollector : public clang::PPCallbacks {
 public:
  EnterCollector(clang::SourceManager& sm, std::set<std::string>* out, bool* saw_user)
      : sm_(sm), out_(out), saw_user_(saw_user) {}

  void FileChanged(clang::SourceLocation loc, FileChangeReason reason,
                   clang::SrcMgr::CharacteristicKind kind,
                   clang::FileID prev) override {
    (void)prev;
    if (reason != clang::PPCallbacks::EnterFile) return;
    const clang::FileID fid = sm_.getFileID(loc);
    if (fid.isInvalid()) return;
    // clang 会把 <built-in> 之类的内存缓冲区也走一遍 EnterFile，它们没有
    // FileEntry，kind 却报成 C_User；只认真正落到磁盘上的文件。
    const auto entry = sm_.getFileEntryRefForID(fid);
    if (!entry) return;
    // 主文件就是前缀本身，它永远是 C_User，不能算作「前缀里混进了用户头」。
    // 除它之外出现 C_User，说明有个非系统头被收进了前缀（-I 目录里的尖括号
    // include 是最常见的来源，-include、#include_next 也能命中）：这类头的内容
    // 必须由渲染器内联展开，一旦进了 PCH，它的声明不再触发 PPCallbacks，
    // 渲染器看不到，输出会静默丢掉它们。
    if (fid != sm_.getMainFileID() && kind == clang::SrcMgr::C_User && saw_user_ != nullptr) {
      if (std::getenv("AC_PCH_DEBUG"))
        std::fprintf(stderr, "PCH_USER %s\n", normalizePath(std::string(entry->getName())).c_str());
      *saw_user_ = true;
    }
    out_->insert(normalizePath(std::string(entry->getName())));
  }

 private:
  clang::SourceManager& sm_;
  std::set<std::string>* out_;
  bool* saw_user_;
};

class PchAction : public clang::GeneratePCHAction {
 public:
  PchAction(std::string out, std::set<std::string>* entered, bool* saw_user)
      : out_(std::move(out)), entered_(entered), saw_user_(saw_user) {}

  bool BeginSourceFileAction(clang::CompilerInstance& ci) override {
    ci.getFrontendOpts().OutputFile = out_;
    return clang::GeneratePCHAction::BeginSourceFileAction(ci);
  }

  void ExecuteAction() override {
    if (entered_ != nullptr) {
      clang::CompilerInstance& ci = getCompilerInstance();
      ci.getPreprocessor().addPPCallbacks(
          std::make_unique<EnterCollector>(ci.getSourceManager(), entered_, saw_user_));
    }
    clang::GeneratePCHAction::ExecuteAction();
  }

 private:
  std::string out_;
  std::set<std::string>* entered_ = nullptr;
  bool* saw_user_ = nullptr;
};

class PchActionFactory : public clang::tooling::FrontendActionFactory {
 public:
  PchActionFactory(std::string out, std::set<std::string>* entered, bool* saw_user)
      : out_(std::move(out)), entered_(entered), saw_user_(saw_user) {}

  std::unique_ptr<clang::FrontendAction> create() override {
    return std::make_unique<PchAction>(out_, entered_, saw_user_);
  }

 private:
  std::string out_;
  std::set<std::string>* entered_;
  bool* saw_user_;
};

// 收集导致 PCH 生成失败的错误；它们会写进 .fail 文件，
// 这样缓存坏掉时不带调试构建也能定位原因。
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

  // 让调用方补充一条否决原因，和真正的编译错误一起写进 .fail。
  void note(const std::string& text) {
    if (log_.size() < 4000) {
      log_ += text;
      log_ += '\n';
    }
  }

 private:
  std::string log_;
};

bool fileExists(const std::string& path) {
  return !path.empty() && llvm::sys::fs::exists(path);
}

void removeFile(const std::string& path) {
  if (!path.empty()) llvm::sys::fs::remove(path);
}

// 抢锁的结果必须区分三种情况：拿到锁、锁被别的构建者占着、
// 以及锁文件本身建不出来（目录不可写、磁盘满）。后两者对调用方的
// 含义完全不同：前者说明有人正在干，后者说明这条缓存这轮根本没法建，
// 混在一起会让「目录不可写」被误当成并发而对用户完全静默。
enum class LockResult { Acquired, Busy, Unavailable };

// 锁里写入 PID 与时间戳：构建子进程被强杀时锁会留下来，只有能认出
// 持有者已经不在，才谈得上回收，否则这个 key 会永久停在「无法重建」。
struct LockOwner {
  unsigned long long pid = 0;
  unsigned long long stamp = 0;
};

unsigned long long nowStamp() {
  return static_cast<unsigned long long>(
      std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count());
}

LockOwner readLockOwner(const std::string& path) {
  LockOwner owner;
  std::ifstream in(algocopy::pathOf(path), std::ios::binary);
  if (!in) return owner;
  in >> owner.pid >> owner.stamp;
  return owner;
}

// 持有者进程还在吗。Windows 上没有「探测 PID 是否存在」的 portable 做法，
// 用 OpenProcess 即可；拿不到句柄就当作已退出，交给时间戳兜底。
bool processAlive(unsigned long long pid) {
  if (pid == 0) return false;
#ifdef _WIN32
  HANDLE handle = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                static_cast<DWORD>(pid));
  if (handle == nullptr) return false;
  DWORD code = 0;
  const bool alive = ::GetExitCodeProcess(handle, &code) && code == STILL_ACTIVE;
  ::CloseHandle(handle);
  return alive;
#else
  return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

// 锁是否已经可以回收：持有者进程不在，或锁存在超过了保守的时限
// （进程被杀后 PID 可能被复用，时间戳是第二道保险）。
bool lockIsStale(const LockOwner& owner, const std::string& path) {
  if (owner.pid == 0) {
    // 锁内容在创建后一次写完，正常情况下读不到主人只可能是构建者被强杀在
    // 写入之前，或者文件被外部弄成了空壳。用年龄兜底：刚建立的锁（几秒内）
    // 一律不回收，避免把「创建中」误判成陈旧；久置的空锁才清掉，
    // 否则该 key 会永久锁死——这正是评审指出的缺陷。
    std::error_code ec;
    const auto when = std::filesystem::last_write_time(algocopy::pathOf(path), ec);
    if (ec) return false;
    const auto age = std::filesystem::file_time_type::clock::now() - when;
    return age > std::chrono::seconds(15);
  }
  constexpr unsigned long long kMaxAgeSeconds = 15 * 60;
  const unsigned long long now = nowStamp();
  if (owner.stamp != 0 && now > owner.stamp && now - owner.stamp > kMaxAgeSeconds) return true;
  return !processAlive(owner.pid);
}

// openFile 的错误码是平台原生的：Windows 上「已存在」是 ERROR_FILE_EXISTS，
// POSIX 上才是 errc::file_exists。两个都认，避免把并发误判成不可用。
bool isFileExistsError(const std::error_code& ec) {
  if (ec == std::errc::file_exists) return true;
#ifdef _WIN32
  return ec.value() == ERROR_FILE_EXISTS || ec.value() == ERROR_ALREADY_EXISTS;
#else
  return ec.value() == EEXIST;
#endif
}

LockResult acquireBuildLock(const std::string& path) {
  if (path.empty()) return LockResult::Unavailable;
  for (int attempt = 0; attempt < 2; ++attempt) {
    bool created = false;
    bool exists = false;
#ifdef _WIN32
    // 必须用 Win32 的 CREATE_NEW：这是唯一有原子性保证的「不存在才创建」。
    // llvm::sys::fs::openFile 在 Windows 上要经过 Twine 与错误码转换，
    // 实测并发下多个进程会同时判定创建成功，等于锁根本没起作用。
    HANDLE handle = ::CreateFileW(algocopy::pathOf(path).c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
      // 内容必须在关闭句柄前一次写完：先建空文件再补写，会让并发方读到
      // 一个「存在但没有主人」的锁，那是判断陈旧时最容易出岔子的时刻。
      const std::string payload = std::to_string(llvm::sys::Process::getProcessId()) + " " +
                                  std::to_string(nowStamp()) + "\n";
      DWORD written = 0;
      ::WriteFile(handle, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr);
      ::FlushFileBuffers(handle);
      ::CloseHandle(handle);
      created = true;
    } else {
      const DWORD err = ::GetLastError();
      exists = err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS;
    }
#else
    std::error_code ec;
    int fd = -1;
    ec = llvm::sys::fs::openFileForWrite(path, fd, llvm::sys::fs::CD_CreateNew,
                                         llvm::sys::fs::OF_None);
    if (!ec) {
      llvm::sys::Process::SafelyCloseFileDescriptor(fd);
      std::ofstream owner(algocopy::pathOf(path), std::ios::binary | std::ios::trunc);
      owner << llvm::sys::Process::getProcessId() << ' ' << nowStamp() << '\n';
      owner.flush();
      created = true;
    } else {
      exists = isFileExistsError(ec);
    }
#endif
    if (created) return LockResult::Acquired;
    // 只有「文件已存在」才算并发；其余错误（目录不可写、磁盘满）直接上报，
    // 不能当成有人在构建。
    if (!exists) return LockResult::Unavailable;
    if (lockIsStale(readLockOwner(path), path)) {
      // 陈旧锁：删掉后重试一次，把上一次被强杀的构建者留下的门闩打开。
      removeFile(path);
      continue;
    }
    return LockResult::Busy;
  }
  return LockResult::Busy;
}

// 缓存保留多少条记录。一条前缀对应一份 18MB 左右的 .pch，而不同语言标准、
// -D 组合和项目开头常常落在不同的前缀上；留得太少会在它们之间来回切换时
// 互相淘汰，每次都退回冷解析（约 1.6s）。默认 6 条约合 110MB。
// ALGOCOPY_PCH_KEEP 可覆盖，取值 1..64，非法值退回默认。
constexpr size_t kDefaultPchKeep = 6;

size_t pchKeepLimit() {
  const char* raw = std::getenv("ALGOCOPY_PCH_KEEP");
  if (raw == nullptr || *raw == 0) return kDefaultPchKeep;
  char* end = nullptr;
  const long long value = std::strtoll(raw, &end, 10);
  if (end == raw || value < 1 || value > 64) return kDefaultPchKeep;
  return static_cast<size_t>(value);
}

// 删除最旧的记录，直到连同刚构建的那条在内不超过保留上限。
// .fail 标记不参与淘汰：它是「这条前缀永远建不起来」的结论，删掉会让
// 后续每次运行都重试一遍注定失败的构建。
void pruneCache(const std::string& dir, const std::string& keep) {
  const size_t limit = pchKeepLimit();
  std::error_code ec;
  std::vector<std::pair<std::filesystem::file_time_type, std::string>> entries;
  std::filesystem::directory_iterator it(dir, ec);
  if (ec) return;
  // 被强杀的构建会留下 18MB 的 <key>.tmp.<pid>；这里顺手回收超过一小时的，
  // 避免这些半成品无限堆积。正在跑的构建临时文件都很新，不会被误删。
  const auto stale_before =
      std::filesystem::file_time_type::clock::now() - std::chrono::hours(1);
  for (const auto& entry : it) {
    const std::string name = entry.path().filename().string();
    // clang 写 PCH 的临时文件叫 <key>.tmp-<随机>.<pid>.tmp，注意第一段是
    // 「.tmp-」而不是「.tmp.」，按字面找 ".tmp." 一个都匹配不上。
    // 这里只用「文件名里出现 .tmp」这个更宽的判据：真正的缓存文件只有
    // .pch/.h/.entered/.job/.lock/.fail，不会被误伤。
    if (name.find(".tmp") != std::string::npos) {
      std::error_code tec;
      const auto when = std::filesystem::last_write_time(entry.path(), tec);
      if (!tec && when < stale_before) removeFile(entry.path().string());
      continue;
    }
    if (entry.path().extension() != ".pch") continue;
    if (entry.path().stem().string() == keep) continue;
    std::error_code tec;
    const auto when = std::filesystem::last_write_time(entry.path(), tec);
    if (tec) continue;
    entries.emplace_back(when, entry.path().string());
  }
  // 刚构建的那条占一个名额，其余按修改时间从新到旧保留 limit - 1 条。
  if (entries.size() + 1 <= limit) return;
  std::sort(entries.begin(), entries.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });
  for (size_t i = limit - 1; i < entries.size(); ++i) {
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
      // 开头处的注释与空行不携带任何预处理状态。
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
  // 缓存格式版本：前缀的准入规则一旦变化（例如 v2 起拒绝混入用户头的记录），
  // 旧 key 下那批坏记录必须整体失效，否则升级后用户仍会读到旧 PCH。
  material += '\x1d';
  material += "algocopy-pch-v4";
  for (const std::string& part : cmd) {
    material += '\x1f';
    material += part;
  }
  material += '\x1e';
  material += plan.prefix_text;
  material += '\x1b';
  material += includeEnvFingerprint(cmd);
  plan.key = hex64(fnv1a(material));
  plan.prefix_path = plan.cache_dir + "/" + plan.key + ".h";
  plan.pch_path = plan.cache_dir + "/" + plan.key + ".pch";
  plan.job_path = plan.cache_dir + "/" + plan.key + ".job";
  plan.lock_path = plan.cache_dir + "/" + plan.key + ".lock";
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

PchSpawnResult spawnPchBuild(const PchPlan& plan, const std::vector<std::string>& cmd,
                             const char* argv0) {
  // 锁不在这里抢，而是交给子进程：父进程写完 job 就退出，若由它持锁，
  // 锁里记的 PID 在子进程真正构建时就已死亡，别的进程会立刻判成陈旧并接管，
  // 互斥形同虚设（实测 8 进程能有 4 个同时「抢到」）。
  // 这里只做一次尽力而为的快速判定，避免给已经有缓存的情况白起进程。
  if (pchIsAvailable(plan)) return PchSpawnResult::Skipped;
  {
    std::ofstream job(algocopy::pathOf(plan.job_path), std::ios::binary | std::ios::trunc);
    if (!job) return PchSpawnResult::Failed;
    job << "OUT\t" << plan.pch_path << '\n';
    job << "PREFIX\t" << plan.prefix_path << '\n';
    for (const std::string& arg : cmd) job << "ARG\t" << arg << '\n';
  }
  const std::string self =
      llvm::sys::fs::getMainExecutable(argv0, (void*)&spawnPchBuild);
  if (self.empty()) {
    removeFile(plan.job_path);
    return PchSpawnResult::Failed;
  }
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
  if (failed) {
    removeFile(plan.job_path);
    return PchSpawnResult::Failed;
  }
  return PchSpawnResult::Spawned;
}

// 构建子进程退出时释放锁的守卫：不管从哪条分支返回，只要锁仍是本次构建
// 抢下的那一把，就把它删掉。缺了它，任何提前返回都会把该 key 永久锁死。
class LockReleaseGuard {
 public:
  LockReleaseGuard(std::string path, unsigned long long owner)
      : path_(std::move(path)), owner_(owner) {}
  ~LockReleaseGuard() {
    if (path_.empty() || owner_ == 0) return;
    const LockOwner owner = readLockOwner(path_);
    if (owner.pid == owner_) removeFile(path_);
  }
  LockReleaseGuard(const LockReleaseGuard&) = delete;
  LockReleaseGuard& operator=(const LockReleaseGuard&) = delete;

 private:
  std::string path_;
  unsigned long long owner_;
};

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
  // 锁路径按 job 推导（<key>.job → <key>.lock），这样即使 out_path 读不到、
  // 后面提前返回，守卫也能把它放掉。
  std::string lock_path;
  if (job_path.size() > 4 && job_path.compare(job_path.size() - 4, 4, ".job") == 0)
    lock_path = job_path.substr(0, job_path.size() - 4) + ".lock";
  if (out_path.empty() || prefix_path.empty() || !fileExists(prefix_path)) {
    removeFile(job_path);
    return 1;
  }
  // 由子进程自己抢锁：它才是真正要跑完整构建的那个进程，锁里的 PID
  // 在整个构建期间都是活的，别人才会正确判成「有人正在建」。
  switch (acquireBuildLock(lock_path)) {
    case LockResult::Busy:
      // 别人已经在建了，本次不必重复劳动。
      if (!std::getenv("AC_PCH_DEBUG")) removeFile(job_path);
      return 0;
    case LockResult::Unavailable:
      return 1;
    case LockResult::Acquired:
      break;
  }
  LockReleaseGuard release(lock_path, llvm::sys::Process::getProcessId());
  // 抢到锁后再复查：排队期间上一位构建者可能已经发布完缓存。
  if (fileExists(out_path)) {
    if (!std::getenv("AC_PCH_DEBUG")) removeFile(job_path);
    return 0;
  }
  std::vector<std::string> cmd;
  for (std::string arg : args) {
    // 父进程是以 -fsyntax-only 跑的；而 PCH 必须真正写出来。
    if (arg == "-fsyntax-only") continue;
    cmd.push_back(arg);
  }
  cmd.push_back("-x");
  cmd.push_back("c++-header");
  // 临时文件带上进程号：锁偶尔会因上一个构建者被强杀而残留，
  // 唯一名字保证任何情况下都不会有两个构建者写同一个临时文件。
  const std::string stem = out_path.substr(0, out_path.size() - 4);
  const std::string pid = std::to_string(llvm::sys::Process::getProcessId());
  const std::string tmp = stem + ".tmp." + pid;
  const std::string entered_tmp = stem + ".entered.tmp." + pid;
  removeFile(tmp);
  cmd.push_back("-o");
  cmd.push_back(tmp);

  bool ok = false;
  bool saw_user = false;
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
    PchActionFactory factory(tmp, &entered, &saw_user);
    ok = tool.run(&factory) == 0 && fileExists(tmp);
  }
  // 前缀里混进了用户头：这条记录不能留下。PCH 会把那些头的内容藏进 AST，
  // 渲染器再也看不到它们的声明，展开结果会静默缺函数与宏。
  // 写 .fail 让后续运行跳到「无缓存」而不是每轮重试。
  if (ok && saw_user) {
    ok = false;
    quiet.note("prefix pulls in a non-system header; PCH disabled for it");
  }
  if (ok) {
    const std::string entered_path = stem + ".entered";
    // 先写附属清单的临时副本，再原子替换正式文件；.pch 最后发布，
    // 这样读方永远不会看到「有 PCH、清单却是半截或旧版」的中间态。
    const bool entered_ok = writeEnteredFiles(
        entered_tmp, std::vector<std::string>(entered.begin(), entered.end()));
    llvm::sys::fs::remove(entered_path);
    ok = entered_ok && !llvm::sys::fs::rename(entered_tmp, entered_path);
    if (ok) {
      llvm::sys::fs::remove(out_path);
      ok = !llvm::sys::fs::rename(tmp, out_path);
    }
    removeFile(entered_tmp);
    if (ok) pruneCache(std::filesystem::path(out_path).parent_path().string(),
                       std::filesystem::path(out_path).stem().string());
  }
  if (!ok) {
    removeFile(tmp);
    // 写 .fail 前确认锁仍归本次构建：锁被别的进程接管后，这条否决标记会
    // 和它即将发布的有效缓存打架。这里由子进程自己持锁，所以比的是它自己。
    const LockOwner owner = readLockOwner(stem + ".lock");
    if (owner.pid == static_cast<unsigned long long>(llvm::sys::Process::getProcessId())) {
      std::ofstream marker(algocopy::pathOf(stem + ".fail"), std::ios::binary);
      marker << (quiet.log().empty() ? "no diagnostics" : quiet.log());
    }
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

bool pchIsAvailable(const PchPlan& plan) {
  // .fail 也算「已经定论」：这条前缀永远建不起来，不必也不能再试。
  return fileExists(plan.pch_path) ||
         fileExists(plan.pch_path.substr(0, plan.pch_path.size() - 4) + ".fail");
}

bool looksLikePchDamage(const std::string& message) {
  return message.find("PCH") != std::string::npos ||
         message.find("precompiled header") != std::string::npos ||
         message.find("AST file") != std::string::npos;
}

}  // namespace algocopy
