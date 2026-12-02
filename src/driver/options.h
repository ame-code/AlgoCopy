#pragma once
#include <string>
#include <vector>

namespace algocopy {

// Command-line configuration for one expansion.
struct Options {
  std::string main_file;
  std::vector<std::string> include_dirs;
  std::vector<std::string> defines;
  std::vector<std::string> undefs;
  std::string std_version = "c++17";
  // Target triple used for parsing; empty means autodetect from g++.
  std::string target;
  std::string output_file;
  // The implicit macro set used for preprocessing (ONLINE_JUDGE) can be
  // disabled when the target judge's defines are unknown.
  bool no_default_defines = false;
  // When set, conditional directives are left untouched and the raw file
  // text is spliced together instead of trimming declarations.
  bool keep_conditions = false;
  // 展开后再用目标编译器做一次语法检查（--verify），作为「展开前后等价」的兜底。
  bool verify = false;
  // --verify 用的编译器命令，空则取 ALGOCOPY_VERIFY_CMD，再退到 g++。
  std::string verify_command;
  bool use_stdin = false;
  // Path reported for --stdin input, so quoted includes resolve relative to it.
  std::string stdin_name;
  bool help = false;
  bool version = false;
  bool verbose = false;
  std::string error;
};

// Parses argv into Options; on failure returns false and fills `error`.
bool parseOptions(int argc, char** argv, Options& out);
void printUsage(const char* program);

}  // namespace algocopy
