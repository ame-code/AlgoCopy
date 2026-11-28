#include "driver/diagnostic.h"

#include <string>

namespace algocopy {

std::string formatLocation(const std::string& file, unsigned line, unsigned column) {
  return file + ":" + std::to_string(line) + ":" + std::to_string(column);
}

std::string Diagnostic::to_string() const {
  return formatLocation(file, line, column) + ": error: " + message;
}

}  // namespace algocopy
