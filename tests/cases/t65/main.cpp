using Integer = int;
using Trail = long;

Integer value() { return 7; }

struct Unused {
  int x;
};

auto trailing() -> Trail { return 7; }

int main() { return (value() == 7 && trailing() == 7) ? 0 : 1; }
