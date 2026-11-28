#pragma once
#include <string>
#include <vector>

#include "driver/options.h"

namespace algocopy {

// Diagnostics counters reported by --verbose.
struct ExpandStats {
  unsigned included_files = 0;
  unsigned dropped_decls = 0;
};

struct ExpandResult {
  std::string code;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
  unsigned included_files = 0;
  unsigned dropped_decls = 0;
};

// Runs the whole pipeline: parse, collect, filter, render.
ExpandResult expandTranslationUnit(const Options& opts, const char* argv0);

}  // namespace algocopy
