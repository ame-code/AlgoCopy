#pragma once

#include <string>
#include <vector>

namespace algocopy {

// A precompiled header of the leading system #include run of a source file.
// The cache is keyed by the exact compiler configuration, so every translation
// unit that starts with the same headers shares one entry.
struct PchPlan {
  std::string prefix_text;   // the #include lines that make up the prefix
  std::string key;           // cache key derived from flags + prefix text
  std::string cache_dir;
  std::string prefix_path;   // <key>.h  - source the child compiles into the PCH
  std::string pch_path;      // <key>.pch
  std::string job_path;      // <key>.job - handed to the detached child
  std::string entered_path;  // <key>.entered - headers the prefix pulled in
  bool usable = false;       // <key>.pch exists and can be loaded
  bool buildable = false;    // no entry yet, and no previous hard failure
};

// Extracts the leading run of angled #include lines; blank lines and leading
// // comments are allowed, anything else ends the prefix.
std::string leadingSystemIncludes(const std::string& text);

// Builds a plan for main_text. unusable (usable == buildable == false) when the
// file does not begin with system headers or the cache directory is unavailable.
PchPlan planPch(const std::string& main_text, const std::vector<std::string>& cmd);

// Writes <key>.h so the child can compile it.
bool writePchPrefix(const PchPlan& plan);

// Writes the job file and launches "algocopy --pch-build <job>" detached.
bool spawnPchBuild(const PchPlan& plan, const std::vector<std::string>& cmd,
                   const char* argv0);

// Child entry point for --pch-build.
int runPchBuild(const std::string& job_path);

// Drops an entry clang rejected, plus its sidecars.
void dropPch(const PchPlan& plan);

// True when a diagnostic indicates the cache entry itself is the problem, in
// which case the run must be repeated without it.
bool looksLikePchDamage(const std::string& message);

// Headers the cached prefix had already opened; restored so the renderer can
// drop include lines that would be no-ops anyway.
std::vector<std::string> readEnteredFiles(const std::string& path);
bool writeEnteredFiles(const std::string& path, const std::vector<std::string>& files);

}  // namespace algocopy
