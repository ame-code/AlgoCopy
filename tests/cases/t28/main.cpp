#include <cstdio>
#define STR1(x) #x
#define STR(x) STR1(x)
#define JOIN1(a, b) a##b
#define JOIN(a, b) JOIN1(a, b)
#define VALUE 42
#define UNUSED 7

int main() {
  int JOIN(num, ber) = VALUE;
  std::printf("%s %d\n", STR(VALUE), number);
  return 0;
}
