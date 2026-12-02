#include "driver/options.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace algocopy {

// CLI 解析所用的工具链是自动探测的；只有命令行给出的目录会叠加在它之上。

namespace {

bool startsWith(const std::string& s, const char* prefix) {
  return s.rfind(prefix, 0) == 0;
}

// 同时接受 --name=value 与 --name value 两种写法。
bool takeValue(int argc, char** argv, int& i, const std::string& arg,
               const char* long_name, std::string& out) {
  const std::string eq = std::string(long_name) + "=";
  if (startsWith(arg, eq.c_str())) {
    out = arg.substr(eq.size());
    return true;
  }
  if (arg == long_name) {
    if (i + 1 >= argc) return false;
    out = argv[++i];
    return true;
  }
  return false;
}

// 展开环境变量里的 ${NAME}、$NAME 与 %NAME%，以及开头的 ~。
std::string expandEnv(const std::string& in) {
  const char* home = std::getenv("HOME");
  if (!home) home = std::getenv("USERPROFILE");
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    const char ch = in[i];
    if (ch == '~' && i == 0 && home) {
      out += home;
      ++i;
      continue;
    }
    if (ch == 36 && i + 1 < in.size() && in[i + 1] == '{') {
      const size_t close = in.find('}', i + 2);
      if (close != std::string::npos) {
        const std::string name = in.substr(i + 2, close - i - 2);
        if (const char* v = std::getenv(name.c_str())) out += v;
        i = close + 1;
        continue;
      }
    }
    if (ch == 36 && i + 1 < in.size() &&
        (std::isalpha(static_cast<unsigned char>(in[i + 1])) || in[i + 1] == '_')) {
      size_t j = i + 1;
      while (j < in.size() &&
             (std::isalnum(static_cast<unsigned char>(in[j])) || in[j] == '_'))
        ++j;
      const std::string name = in.substr(i + 1, j - i - 1);
      if (const char* v = std::getenv(name.c_str())) out += v;
      i = j;
      continue;
    }
    if (ch == '%') {
      const size_t close = in.find('%', i + 1);
      if (close != std::string::npos && close > i + 1) {
        const std::string name = in.substr(i + 1, close - i - 1);
        if (const char* v = std::getenv(name.c_str())) {
          out += v;
          i = close + 1;
          continue;
        }
      }
    }
    out.push_back(ch);
    ++i;
  }
  return out;
}

// 允许 c++17/c++20/c++23/c++26 以及等价的 gnu++NN 写法；前端本体接受更宽的
// 取值，这里只挡住明显的拼写错误，避免把无效的 -std 传给 Clang 才报错。
bool isValidStd(const std::string& value) {
  static const char* const kAllowed[] = {"c++17", "c++20", "c++23", "c++26",
                                        "gnu++17", "gnu++20", "gnu++23", "gnu++26"};
  for (const char* v : kAllowed)
    if (value == v) return true;
  return false;
}
}  // namespace

bool parseOptions(int argc, char** argv, Options& out) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    std::string value;
    if (arg == "--version") {
      out.version = true;
      continue;
    }
    if (arg == "-h" || arg == "--help") {
      out.help = true;
      continue;
    }
    if (arg == "-v" || arg == "--verbose") {
      out.verbose = true;
      continue;
    }
    if (arg == "--stats-json") {
      out.stats_json = true;
      continue;
    }
    if (arg == "--line-directives") {
      out.line_directives = true;
      continue;
    }
    if (arg == "--watch") {
      out.watch = true;
      continue;
    }
    if (arg == "--keep-conditions") {
      out.keep_conditions = true;
      continue;
    }
    if (arg == "--no-default-defines") {
      out.no_default_defines = true;
      continue;
    }
    if (takeValue(argc, argv, i, arg, "--stdin-name", value)) {
      out.stdin_name = value;
      continue;
    }
    if (arg == "--stdin") {
      out.use_stdin = true;
      continue;
    }
    if (startsWith(arg, "-I") && arg.size() > 2) {
      out.include_dirs.push_back(arg.substr(2));
      continue;
    }
    if (startsWith(arg, "-D") && arg.size() > 2) {
      out.defines.push_back(arg.substr(2));
      continue;
    }
    if (startsWith(arg, "-U") && arg.size() > 2) {
      out.undefs.push_back(arg.substr(2));
      continue;
    }
    if (arg == "-I" || arg == "--include" || arg == "-D" || arg == "--define" ||
        arg == "-U" || arg == "--undef" || arg == "-o" || arg == "--output" ||
        startsWith(arg, "-o")) {
      if (arg == "-o") {
        if (i + 1 >= argc) { out.error = "missing value for -o"; return false; }
        out.output_file = argv[++i];
        continue;
      }
      if (startsWith(arg, "-o") && arg.size() > 2) {
        out.output_file = arg.substr(2);
        continue;
      }
      if (i + 1 >= argc) { out.error = "missing value for " + arg; return false; }
      const std::string v = argv[++i];
      if (arg == "-I" || arg == "--include") out.include_dirs.push_back(v);
      else if (arg == "-D" || arg == "--define") out.defines.push_back(v);
      else if (arg == "-U" || arg == "--undef") out.undefs.push_back(v);
      else if (arg == "-o" || arg == "--output") out.output_file = v;
      continue;
    }
    if (takeValue(argc, argv, i, arg, "--std", value)) {
      out.std_version = value;
      continue;
    }
    if (takeValue(argc, argv, i, arg, "--target", value)) {
      out.target = value;
      continue;
    }
    if (takeValue(argc, argv, i, arg, "--verify-cmd", value)) {
      out.verify_command = value;
      continue;
    }
    if (arg == "--verify") {
      out.verify = true;
      continue;
    }
    if (!arg.empty() && arg[0] == '-') {
      out.error = "unknown option: " + arg;
      return false;
    }
    if (out.main_file.empty()) {
      out.main_file = arg;
    } else {
      out.error = "unexpected argument: " + arg;
      return false;
    }
  }
  if (!isValidStd(out.std_version)) {
    out.error = "invalid --std value: " + out.std_version +
                " (expected c++17, c++20, c++23 or c++26)";
    return false;
  }
  for (std::string& dir : out.include_dirs) dir = expandEnv(dir);
  return true;
}

void printUsage(const char* program) {
  std::printf("AlgoCopy - expand a multi-file C++ solution into one TU\n\n");
  std::printf("usage: %s [options] <main.cpp>\n", program);
  std::printf("       %s [options] --stdin\n\n", program);
  std::printf("options:\n");
  std::printf("  -I, --include <dir>   add an include directory\n");
  std::printf("  -D, --define <name>   predefine a macro\n");
  std::printf("  -U, --undef <name>    undefine a macro\n");
  std::printf("  --std=<ver>           c++17 (default), c++20, c++23, c++26\n");
  std::printf("  --target=<triple>     target triple (default: autodetect via g++,\n");
  std::printf("                        ALGOCOPY_TARGET overrides the autodetect)\n");
  std::printf("  -o, --output <file>   write to file (default: stdout)\n");
  std::printf("  --keep-conditions     keep #if/#ifdef structure and all code as-is\n");
  std::printf("  --no-default-defines  do not predefine ONLINE_JUDGE\n");
  std::printf("  --verify              compile the result with g++ to check it\n");
  std::printf("  --verify-cmd <cmd>    compiler used by --verify (default: g++,\n");
  std::printf("                        or ALGOCOPY_VERIFY_CMD)\n");
  std::printf("  --version             print the version and exit\n");
  std::printf("  --stdin               read the main file from stdin\n");
  std::printf("  --stdin-name <path>   treat stdin as this file (relative #include)\n");
  std::printf("  --line-directives     emit #line directives so errors point at the source\n");
  std::printf("  --stats-json          print one JSON line of statistics to stderr\n");
  std::printf("  --watch               re-expand when the input or a header changes (needs -o)\n");
  std::printf("  -v, --verbose         print statistics\n");
  std::printf("  -h, --help            show this help\n");
}

}  // namespace algocopy