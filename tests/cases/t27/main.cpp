#include <cstdio>

template <class T>
struct Printer {
  static int show(T) { return 0; }
};

template <class T>
struct Printer<T*> {
  static int show(T* p) { return *p; }
};

int main() {
  int value = 9;
  std::printf("%d\n", Printer<int*>::show(&value));
  return 0;
}
