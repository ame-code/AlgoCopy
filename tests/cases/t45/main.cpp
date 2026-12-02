#include <tuple>
#include <vector>

namespace reed {
using index_t = unsigned;

// 这个 tuple 与它的 std 适配特化都没有被 main 使用，应当整体裁掉。
template <class... Ts>
struct tuple : std::tuple<Ts...> {
    using std::tuple<Ts...>::tuple;
    tuple() = default;
    tuple(const tuple&) = default;

    template <index_t I>
    int index() const { return I; }
};

template <class T>
struct vector {
    T* data = nullptr;
    int size() const { return 3; }
};
}

namespace std {
template <class... Ts>
struct tuple_size<reed::tuple<Ts...>> : integral_constant<size_t, sizeof...(Ts)> {};
}

using reed::tuple;
using reed::vector;

int main() {
    vector<int> v;
    return v.size() == 3 ? 0 : 1;
}
