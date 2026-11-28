#include <tuple>

namespace reed {
using index_t = unsigned;

template <class T>
concept supported = sizeof(T) > 0;

template <class... Ts>
struct tuple : std::tuple<Ts...> {
    using std::tuple<Ts...>::tuple;
    tuple() = default;
    tuple(const tuple&) = default;

    template <index_t I>
    int index() const { return I; }

    friend int inspect(tuple) requires (supported<Ts> && ...) { return 7; }
};
}

namespace std {
template <class... Ts>
struct tuple_size<reed::tuple<Ts...>> : integral_constant<size_t, sizeof...(Ts)> {};
}

using reed::tuple;

int main() {
    tuple t{};
    return inspect(t) == 7 ? 0 : 1;
}
