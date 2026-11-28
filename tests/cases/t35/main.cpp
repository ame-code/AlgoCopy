#include <cstdio>

template <class T>
struct Box {
  static int value() { return 1; }
};

template <>
struct Box<int> {
  static int value() { return 2; }
};

template <class T>
struct Box<T*> {
  static int value() { return 3; }
};

template <class T>
struct UnusedFamily {
  static int value() { return 4; }
};

template <>
struct UnusedFamily<int> {
  static int value() { return 5; }
};

int main() {
  std::printf("%d\n", Box<char>::value());
  return 0;
}
