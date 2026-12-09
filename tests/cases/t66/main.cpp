#define SUM(a, b) \
  ((a) + \
   (b))
#define VALUE \
  7

int main() { return SUM(VALUE, 0) != 7; }
