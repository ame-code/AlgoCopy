#pragma once
#include <string>
#include <vector>

namespace algocopy {

// 一次展开所用的命令行配置。
struct Options {
  std::string main_file;
  std::vector<std::string> include_dirs;
  std::vector<std::string> defines;
  std::vector<std::string> undefs;
  std::string std_version = "c++17";
  // 解析时使用的 target triple；留空表示从 g++ 自动探测。
  std::string target;
  std::string output_file;
  // 预处理时隐含的宏集（ONLINE_JUDGE）可以关掉，
  // 用于目标评测机定义了哪些宏尚不清楚的情况。
  bool no_default_defines = false;
  // 开启后条件指令原样保留，走直接拼接原始文件文本的路径，
  // 而不是裁剪声明。
  bool keep_conditions = false;
  // 展开后再用目标编译器做一次语法检查（--verify），作为「展开前后等价」的兜底。
  bool verify = false;
  // --verify 用的编译器命令，空则取 ALGOCOPY_VERIFY_CMD，再退到 g++。
  std::string verify_command;
  // --verify-isolated：不带任何 -I 再编译一次，模拟 OJ 环境以证明输出自包含。
  // 比 --verify 更严格，二者同时给出时以它为准。
  bool verify_isolated = false;
  bool use_stdin = false;
  // --stdin 输入对外报告的路径，引号形式的 include 会相对它解析。
  std::string stdin_name;
  // --stats-json：把统计信息以一行 JSON 写到 stderr，供插件和 CI 解析。
  bool stats_json = false;
  // --line-directives：在展开结果里插入 #line，让编译器报错能指回原始文件。
  bool line_directives = false;
  // --watch：文件变化后自动重新展开（需要配合 -o）。
  bool watch = false;
  bool help = false;
  bool version = false;
  bool verbose = false;
  std::string error;
};

// 把 argv 解析进 Options；失败时返回 false 并填好 `error`。
bool parseOptions(int argc, char** argv, Options& out);
void printUsage(const char* program);

}  // namespace algocopy
