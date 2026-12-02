#include "vfs/filebytes.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include "vfs/utf8path.h"

namespace algocopy {

int FileBytes::add(const std::string& path, const std::string& content) {
  for (size_t i = 0; i < paths.size(); ++i) {
    if (paths[i] == path) return static_cast<int>(i);
  }
  paths.push_back(path);
  bytes.push_back(content);
  return static_cast<int>(paths.size() - 1);
}

int FileBytes::find(const std::string& path) const {
  for (size_t i = 0; i < paths.size(); ++i) {
    if (paths[i] == path) return static_cast<int>(i);
  }
  return -1;
}

FileStore& FileStore::instance() {
  static FileStore store;
  return store;
}

void FileStore::put(const std::string& path, std::string content) {
  map_[path] = std::move(content);
}

void FileStore::clear() { map_.clear(); }

const std::string* FileStore::readDisk(const std::string& path) {
  std::ifstream in(algocopy::pathOf(path), std::ios::binary);
  if (!in.good()) return nullptr;
  std::ostringstream ss;
  ss << in.rdbuf();
  static std::string buf;
  buf = ss.str();
  return &buf;
}

const std::string* FileStore::get(const std::string& path) {
  const auto it = map_.find(path);
  if (it != map_.end()) return &it->second;
  const std::string* disk = readDisk(path);
  if (!disk) return nullptr;
  auto ins = map_.emplace(path, *disk);
  return &ins.first->second;
}

std::string normalizePath(const std::string& path) {
  std::error_code ec;
  std::filesystem::path p = pathOf(path);
  std::filesystem::path abs = std::filesystem::absolute(p, ec);
  if (ec) abs = p;
  std::filesystem::path canon = std::filesystem::weakly_canonical(abs, ec);
  if (!ec) abs = canon;
  const std::u8string u8 = abs.generic_u8string();
  std::string out(reinterpret_cast<const char*>(u8.data()), u8.size());
  while (out.size() > 1 && (out.back() == '/' || out.back() == '\\')) out.pop_back();
  return out;
}

}  // namespace algocopy
