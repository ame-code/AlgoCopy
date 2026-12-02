#include <cstdio>
#include <vector>

#ifdef _WIN32
#include <windows.h>  // 必须排在 shellapi.h 之前（HDROP、DECLSPEC_IMPORT）
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#endif
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include "llvm/Config/llvm-config.h"

#include "driver/expand.h"
#include "driver/options.h"
#include "driver/pch.h"
#include "vfs/utf8path.h"

#ifdef _WIN32
namespace {

std::string toUtf8(const wchar_t* wide) {
  if (wide == nullptr) return std::string();
  const int len = ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
  if (len <= 1) return std::string();
  std::string out(static_cast<size_t>(len) - 1, '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), len, nullptr, nullptr);
  return out;
}

// CRT 按 ANSI 代码页把命令行拆成 argv，当前区域设置之外的路径会被它弄坏
// （中文目录名会变成打不开的字节）。宽字符命令行是无损的：改为解析它。
std::vector<std::string> utf8Arguments() {
  std::vector<std::string> args;
  int count = 0;
  LPWSTR* wide = ::CommandLineToArgvW(::GetCommandLineW(), &count);
  if (wide == nullptr) return args;
  for (int i = 0; i < count; ++i) args.push_back(toUtf8(wide[i]));
  ::LocalFree(wide);
  return args;
}

}  // namespace
#endif

namespace {

// JSON 字符串转义。这里只处理一行统计要用的最小集合，非 ASCII 字节原样输出。
std::string jsonEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (byte < 0x20) {
          char buffer[8];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", byte);
          out += buffer;
        } else {
          out += ch;
        }
    }
  }
  return out;
}

// --stats-json：把一次展开的统计压成一行 JSON 打到 stderr，方便插件或脚本解析。
void printStatsJson(const algocopy::Options& opts, const algocopy::ExpandResult& result) {
  std::string line = "{\"file\":\"";
  line += jsonEscape(opts.use_stdin ? std::string("<stdin>") : opts.main_file);
  line += "\",\"included\":" + std::to_string(result.included_files);
  line += ",\"kept\":" + std::to_string(result.kept_decls);
  line += ",\"dropped\":" + std::to_string(result.dropped_decls);
  line += ",\"bytes\":" + std::to_string(result.code.size());
  line += ",\"files\":[";
  for (size_t i = 0; i < result.files.size(); ++i) {
    if (i != 0) line += ",";
    line += "\"" + jsonEscape(result.files[i]) + "\"";
  }
  line += "]}";
  std::fprintf(stderr, "%s\n", line.c_str());
}

// 把展开结果写出去：stdout 或 -o 指定的文件。返回 0 表示已落盘。
int writeOutput(const algocopy::Options& opts, const algocopy::ExpandResult& result) {
  if (opts.output_file.empty()) {
#ifdef _WIN32
    // 文本已归一化为 LF，别让 CRT 再把 CR 加回去。
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::fwrite(result.code.data(), 1, result.code.size(), stdout);
    return 0;
  }
  std::ofstream out(algocopy::pathOf(opts.output_file), std::ios::binary);
  if (!out) {
    std::fprintf(stderr, "algocopy: cannot write %s\n", opts.output_file.c_str());
    return 1;
  }
  out.write(result.code.data(), static_cast<std::streamsize>(result.code.size()));
  return 0;
}

// 展开一次、校验一次、写一次。watched 非空时回填本次涉及的用户文件。
int expandAndWrite(const algocopy::Options& opts, const char* argv0,
                   std::vector<std::string>* watched) {
  const algocopy::ExpandResult result = algocopy::expandTranslationUnit(opts, argv0);
  if (watched != nullptr) *watched = result.files;
  for (const std::string& w : result.warnings) std::fprintf(stderr, "%s\n", w.c_str());
  if (!result.errors.empty()) {
    for (const std::string& e : result.errors) std::fprintf(stderr, "%s\n", e.c_str());
    return 1;
  }
  // --verify：展开结果再交给目标编译器检查一次。失败时不写输出文件，
  // 免得用户拿着一份编译不过的代码去提交。
  if (opts.verify) {
    std::vector<std::string> verify_errors;
    if (!algocopy::verifyExpandedCode(opts, result.code, &verify_errors)) {
      for (const std::string& e : verify_errors) std::fprintf(stderr, "%s\n", e.c_str());
      return 1;
    }
    if (opts.verbose) std::fprintf(stderr, "algocopy: verify ok\n");
  }
  if (const int code = writeOutput(opts, result); code != 0) return code;
  if (opts.verbose) {
    std::fprintf(stderr,
                 "algocopy: %u file(s), %u decl(s) kept, %u decl(s) dropped, %zu byte(s)\n",
                 result.included_files, result.kept_decls, result.dropped_decls,
                 result.code.size());
  }
  if (opts.stats_json) printStatsJson(opts, result);
  return 0;
}

// 一批文件的时间戳指纹。读不到的文件按 -1 参与，删掉或重建都能触发变化。
std::uint64_t stampOf(const std::vector<std::string>& files) {
  std::uint64_t hash = 1469598103934665603ull;
  for (const std::string& file : files) {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(algocopy::pathOf(file), error);
    const long long value = error ? -1 : static_cast<long long>(time.time_since_epoch().count());
    hash = (hash ^ static_cast<std::uint64_t>(value)) * 1099511628211ull;
  }
  return hash;
}

// --watch：轮询主文件与所有用户头文件，变了就重新展开并覆盖输出。
int watchAndExpand(const algocopy::Options& opts, const char* argv0) {
  std::vector<std::string> watched;
  if (const int code = expandAndWrite(opts, argv0, &watched); code != 0) return code;
  std::fprintf(stderr, "algocopy: watching %zu file(s) -> %s (Ctrl+C to stop)\n",
               watched.size(), opts.output_file.c_str());
  std::uint64_t seen = stampOf(watched);
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const std::uint64_t now = stampOf(watched);
    if (now == seen) continue;
    std::fprintf(stderr, "algocopy: change detected, re-expanding\n");
    std::vector<std::string> next;
    const int code = expandAndWrite(opts, argv0, &next);
    // 展开失败时保留上一份监控列表，用户继续改文件还能触发重来。
    if (code == 0 && !next.empty()) watched = next;
    seen = stampOf(watched);
  }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  std::vector<std::string> args = utf8Arguments();
  std::vector<char*> pointers;
  pointers.reserve(args.size());
  for (std::string& arg : args) pointers.push_back(arg.data());
  if (!pointers.empty()) {
    argc = static_cast<int>(pointers.size());
    argv = pointers.data();
  }
#endif
  // 填充 PCH 缓存的分离工作进程；绝不往父进程的流里打印。
  if (argc == 3 && std::string(argv[1]) == "--pch-build")
    return algocopy::runPchBuild(argv[2]);
  algocopy::Options opts;
  if (!algocopy::parseOptions(argc, argv, opts)) {
    std::fprintf(stderr, "algocopy: %s\n", opts.error.c_str());
    std::fprintf(stderr, "try '%s --help' for more information\n", argv[0]);
    return 2;
  }
  if (opts.version) {
    std::printf("algocopy %s (LLVM %s)\n", ALGOCOPY_VERSION, LLVM_VERSION_STRING);
    return 0;
  }
  if (opts.help) {
    algocopy::printUsage(argv[0]);
    return 0;
  }
  // --watch 必须有落盘目标，否则每轮只能往 stdout 刷，没法用于编辑器。
  if (opts.watch && opts.output_file.empty()) {
    std::fprintf(stderr, "algocopy: --watch needs -o <file>\n");
    return 2;
  }
  if (opts.watch) return watchAndExpand(opts, argv[0]);
  return expandAndWrite(opts, argv[0], nullptr);
}
