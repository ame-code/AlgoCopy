#include <cstdio>
#include <vector>

#ifdef _WIN32
#include <windows.h>  // must precede shellapi.h (HDROP, DECLSPEC_IMPORT)
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#endif
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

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

// The CRT turns the command line into argv through the ANSI code page, which
// mangles every path outside the current locale (a Chinese directory becomes
// unopenable bytes). The wide command line is lossless: decode that instead.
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
  // Detached worker that fills the precompiled-header cache; never prints to the
  // parent's streams.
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
  const algocopy::ExpandResult result = algocopy::expandTranslationUnit(opts, argv[0]);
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
  if (opts.output_file.empty()) {
#ifdef _WIN32
    // The text is already LF-normalized; keep the CRT from doubling the CRs.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::fwrite(result.code.data(), 1, result.code.size(), stdout);
  } else {
    std::ofstream out(algocopy::pathOf(opts.output_file), std::ios::binary);
    if (!out) {
      std::fprintf(stderr, "algocopy: cannot write %s\n", opts.output_file.c_str());
      return 1;
    }
    out.write(result.code.data(), static_cast<std::streamsize>(result.code.size()));
  }
  if (opts.verbose) {
    std::fprintf(stderr,
                 "algocopy: %u file(s), %u decl(s) kept, %u decl(s) dropped, %zu byte(s)\n",
                 result.included_files, result.kept_decls, result.dropped_decls,
                 result.code.size());
  }
  return 0;
}
