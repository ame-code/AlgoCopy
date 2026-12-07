#pragma once

#include <string>
#include <vector>

namespace algocopy {

// 源文件开头那段连续系统 #include 的预编译头。
// 缓存以精确的编译器配置为键，因此所有以相同头文件开头的翻译单元
// 共享同一条缓存记录。
struct PchPlan {
  std::string prefix_text;   // 组成前缀的那些 #include 行
  std::string key;           // 由编译选项 + 前缀文本算出的缓存键
  std::string cache_dir;
  std::string prefix_path;   // <key>.h   —— 子进程据此编译出 PCH 的源文件
  std::string pch_path;      // <key>.pch
  std::string job_path;      // <key>.job —— 交给分离子进程的任务文件
  std::string lock_path;     // <key>.lock —— 同一 key 只允许一个构建者
  std::string entered_path;  // <key>.entered —— 前缀拉进来的头文件清单
  bool usable = false;       // <key>.pch 已存在且能加载
  bool buildable = false;    // 尚无记录，且没有过一次硬失败
};

// 提取开头那段连续的尖括号 #include；空行与前置的
// // 注释是允许的，其他任何内容都会终止这段前缀。
std::string leadingSystemIncludes(const std::string& text);

// 为 main_text 构造一份计划。文件不以系统头开头，或缓存目录不可用时，
// 结果为不可用（usable == buildable == false）。
PchPlan planPch(const std::string& main_text, const std::vector<std::string>& cmd);

// 写出 <key>.h，供子进程编译。
bool writePchPrefix(const PchPlan& plan);

// 写出任务文件并以分离方式启动 "algocopy --pch-build <job>"。
// Skipped 表示另一个进程已持有该 key 的锁，本轮不再重复构建；
// 它与 Failed（真的启动不了）必须分开，否则调用方的回退会绕过锁。
enum class PchSpawnResult { Spawned, Skipped, Failed };
PchSpawnResult spawnPchBuild(const PchPlan& plan, const std::vector<std::string>& cmd,
                             const char* argv0);

// --pch-build 的子进程入口。
int runPchBuild(const std::string& job_path);

// 丢弃被 clang 拒绝的缓存记录，连同它的附属文件。
void dropPch(const PchPlan& plan);

// 该 key 现在是否已经有可用缓存（或已被明确否决）。
// 调用方必须在真正动手构建前重新问一次：冷启动前端要一两秒，
// 这期间别的进程可能已经把同一份 PCH 建好了。
bool pchIsAvailable(const PchPlan& plan);

// 当某条诊断表明问题出在缓存记录本身时返回真，
// 这种情况下必须不带缓存重跑一次。
bool looksLikePchDamage(const std::string& message);

// 缓存的前缀当初已经打开过的头文件；恢复出来好让渲染器
// 丢掉那些反正也是空操作的 include 行。
std::vector<std::string> readEnteredFiles(const std::string& path);
bool writeEnteredFiles(const std::string& path, const std::vector<std::string>& files);

}  // namespace algocopy
