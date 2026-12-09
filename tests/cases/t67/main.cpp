#include "a.hpp"
#include "b.hpp"
#include "dep.hpp"

int main() { return via_a() + via_b() + value() != 21; }
