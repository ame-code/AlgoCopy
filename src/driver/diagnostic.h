#pragma once
#include <string>
#include <vector>

namespace algocopy {

// One user-visible problem; already formatted with its source location.
struct Diagnostic {
  std::string file;
  unsigned line = 0;
  unsigned column = 0;
  std::string message;
  std::string to_string() const;
};

// Renders clang diagnostics with absolute paths and a deterministic layout.
std::string formatLocation(const std::string& file, unsigned line, unsigned column);

}  // namespace algocopy
