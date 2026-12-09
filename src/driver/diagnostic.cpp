#include "driver/diagnostic.h"

#include <string>

namespace algocopy {

std::string formatLocation(const std::string& file, unsigned line, unsigned column) {
  return file + ":" + std::to_string(line) + ":" + std::to_string(column);
}

}  // namespace algocopy
