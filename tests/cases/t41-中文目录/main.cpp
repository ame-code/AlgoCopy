#include <cstdio>

int square(int x) { return x * x; }

int never_called(int x) { return x + 1; }

int main() {
    std::printf("%d", square(7));
    return 0;
}
