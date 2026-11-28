#pragma once
#include <map>
#include <string>
#include <vector>

namespace algocopy {

// Byte copies of every file touched during preprocessing, indexed by content.
// Paths are normalized absolute paths with forward slashes.
struct FileBytes {
  std::vector<std::string> paths;
  std::vector<std::string> bytes;

  int add(const std::string& path, const std::string& content);
  int find(const std::string& path) const;
  const std::string& operator[](int i) const { return bytes[i]; }
  size_t size() const { return paths.size(); }
};

// Process-wide cache of file contents addressed by normalized path.
// Files that were not registered are read from disk on first use.
class FileStore {
 public:
  static FileStore& instance();

  void put(const std::string& path, std::string content);
  // Returns nullptr when the file cannot be read.
  const std::string* get(const std::string& path);
  // Returns nullptr when the path is not readable.
  static const std::string* readDisk(const std::string& path);

 private:
  std::map<std::string, std::string> map_;
};

// Normalizes a path: absolute, forward slashes, no trailing separator.
std::string normalizePath(const std::string& path);

}  // namespace algocopy
