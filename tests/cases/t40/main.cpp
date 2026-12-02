#include <cstdio>

using i64 = long long;

constexpr i64 MOD = 1000000007;

int unused_helper(int x) {
    return x * 3;
}

struct Sieve {
    i64 n;
    explicit Sieve(i64 limit) : n(limit) {}
    i64 twice() const { return n * 2 % MOD; }
};

int main() {
    Sieve s(21);
    std::printf("%lld", s.twice());
    return 0;
}
