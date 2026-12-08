#pragma once

#include <cstddef>
#include <string>

// 纯文本处理工具：不依赖 Clang/LLVM，可被单元测试单独编译验证。
namespace algocopy {

// 把文本里的 CRLF 与单独的 CR 统一成 LF。输出始终以 LF 结尾由调用方决定。
std::string normalizeEol(std::string text);

// text[i] 起若是一个合法 UTF-8 序列，返回其字节数（ASCII 返回 1）；否则返回 0。
std::size_t utf8SequenceLength(const std::string& text, std::size_t i);

// JSON 字符串转义：控制字符输出为 \uXXXX，合法 UTF-8 原样保留，
// 非法字节替换成 U+FFFD，保证整行 JSON 始终可解析。
std::string jsonEscape(const std::string& text);

// 展开路径里的 ~、${NAME}、$NAME、%NAME%；未定义的环境变量原样保留。
std::string expandEnv(const std::string& in);

}  // namespace algocopy
