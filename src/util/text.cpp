#include "util/text.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace algocopy {

namespace {
constexpr char kLF = static_cast<char>(0x0A);
}  // namespace

std::string normalizeEol(std::string text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    if (ch == 0x0D) {
      if (i + 1 < text.size() && text[i + 1] == 0x0A) ++i;
      out.push_back(kLF);
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

std::size_t utf8SequenceLength(const std::string& text, std::size_t i) {
  const unsigned char lead = static_cast<unsigned char>(text[i]);
  if (lead < 0x80) return 1;
  std::size_t len;
  unsigned int cp;
  if ((lead & 0xE0) == 0xC0) { len = 2; cp = lead & 0x1F; }
  else if ((lead & 0xF0) == 0xE0) { len = 3; cp = lead & 0x0F; }
  else if ((lead & 0xF8) == 0xF0) { len = 4; cp = lead & 0x07; }
  else return 0;
  if (i + len > text.size()) return 0;
  for (std::size_t k = 1; k < len; ++k) {
    const unsigned char cont = static_cast<unsigned char>(text[i + k]);
    if ((cont & 0xC0) != 0x80) return 0;
    cp = (cp << 6) | (cont & 0x3F);
  }
  // 拒绝过长编码、代理区码点与超出 U+10FFFF 的值。
  if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
      (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
      (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
  return len;
}

std::string jsonEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80) {
      const char ch = text[i];
      switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
          if (byte < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", byte);
            out += buffer;
          } else {
            out += ch;
          }
      }
      ++i;
      continue;
    }
    const std::size_t len = utf8SequenceLength(text, i);
    if (len == 0) {
      out += "\\ufffd";  // U+FFFD replacement character
      ++i;
    } else {
      out.append(text, i, len);
      i += len;
    }
  }
  return out;
}

std::string expandEnv(const std::string& in) {
  const char* home = std::getenv("HOME");
  if (!home) home = std::getenv("USERPROFILE");
  std::string out;
  out.reserve(in.size());
  for (std::size_t i = 0; i < in.size();) {
    const char ch = in[i];
    if (ch == '~' && i == 0 && home) {
      out += home;
      ++i;
      continue;
    }
    if (ch == 36 && i + 1 < in.size() && in[i + 1] == '{') {
      const std::size_t close = in.find('}', i + 2);
      if (close != std::string::npos) {
        const std::string name = in.substr(i + 2, close - i - 2);
        if (const char* v = std::getenv(name.c_str())) out += v;
        i = close + 1;
        continue;
      }
    }
    if (ch == 36 && i + 1 < in.size() &&
        (std::isalpha(static_cast<unsigned char>(in[i + 1])) || in[i + 1] == '_')) {
      std::size_t j = i + 1;
      while (j < in.size() &&
             (std::isalnum(static_cast<unsigned char>(in[j])) || in[j] == '_'))
        ++j;
      const std::string name = in.substr(i + 1, j - i - 1);
      if (const char* v = std::getenv(name.c_str())) out += v;
      i = j;
      continue;
    }
    if (ch == '%') {
      const std::size_t close = in.find('%', i + 1);
      if (close != std::string::npos && close > i + 1) {
        const std::string name = in.substr(i + 1, close - i - 1);
        if (const char* v = std::getenv(name.c_str())) {
          out += v;
          i = close + 1;
          continue;
        }
      }
    }
    out.push_back(ch);
    ++i;
  }
  return out;
}

}  // namespace algocopy
