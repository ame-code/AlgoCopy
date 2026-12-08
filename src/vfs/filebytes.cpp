#include "vfs/filebytes.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include "vfs/utf8path.h"

namespace algocopy {

FileStore& FileStore::instance() {
  static FileStore store;
  return store;
}

void FileStore::put(const std::string& path, std::string content) {
  map_[path] = std::move(content);
}

void FileStore::clear() { map_.clear(); }

bool FileStore::readDisk(const std::string& path, std::string& out) {
  std::ifstream in(algocopy::pathOf(path), std::ios::binary);
  if (!in.good()) return false;
  std::ostringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

const std::string* FileStore::get(const std::string& path) {
  const auto it = map_.find(path);
  if (it != map_.end()) return &it->second;
  std::string disk;
  if (!readDisk(path, disk)) return nullptr;
  auto ins = map_.emplace(path, std::move(disk));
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
