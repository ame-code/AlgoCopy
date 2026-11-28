#include <cstdio>

int counter = 0;
static int hidden = 5;
constexpr int kTable[3] = {1, 2, 3};

static int bump() { return ++counter; }

int unused_global = 99;

int main() {
  bump();
  bump();
  std::printf("%d %d %d\n", counter, hidden, kTable[2]);
  return 0;
}
