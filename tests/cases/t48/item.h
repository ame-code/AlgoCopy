#pragma once
#include <algorithm>
#include <map>
struct Item { int v = 0; };
// 只能通过 ADL 被 std::sort / std::map 找到。
inline bool operator<(const Item& a, const Item& b) { return a.v < b.v; }
struct Key { int k = 0; };
inline bool operator<(const Key& a, const Key& b) { return a.k < b.k; }
inline bool operator==(const Key& a, const Key& b) { return a.k == b.k; }