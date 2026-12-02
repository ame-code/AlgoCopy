#pragma once
#include <map>
#include <string>
#include <vector>

namespace algocopy {

// 预处理期间碰到过的每个文件的字节副本，按内容索引入表。
// 其中的路径是规范化后的绝对路径，使用正斜杠。
struct FileBytes {
  std::vector<std::string> paths;
  std::vector<std::string> bytes;

  int add(const std::string& path, const std::string& content);
  int find(const std::string& path) const;
  const std::string& operator[](int i) const { return bytes[i]; }
  size_t size() const { return paths.size(); }
};

// 进程级的文件内容缓存，按规范化路径寻址。
// 未登记过的文件在首次使用时从磁盘读取。
class FileStore {
 public:
  static FileStore& instance();

  void put(const std::string& path, std::string content);
  // 丢弃全部缓存内容。`--watch` 在同一个进程里反复展开，若不清空，
  // 第二次展开会读到第一轮的头文件字节，改动静默丢失。
  void clear();
  // 文件读不出来时返回 nullptr。
  const std::string* get(const std::string& path);
  // 路径不可读时返回 nullptr。
  static const std::string* readDisk(const std::string& path);

 private:
  std::map<std::string, std::string> map_;
};

// 规范化路径：绝对路径、正斜杠、末尾不带分隔符。
std::string normalizePath(const std::string& path);

}  // namespace algocopy
