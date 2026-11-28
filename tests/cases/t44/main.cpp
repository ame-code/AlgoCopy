#include "aliases.hpp"
#include <array>
#include <cstdio>

int main() {
    std::array values{3, 1, 2};
    ranges::sort(values);
    for (int i : views::iota(0, 3)) std::printf("%d\n", values[i]);
}
