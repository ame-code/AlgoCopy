#pragma once
#include <vector>
const int MAXN = 64;
// 一条语句声明多个名字：只截取第一个会把语句切断。
struct Edge { int to, w; } edges[MAXN];
int head[MAXN], ecnt;
inline void add(int u, int v, int w) { edges[ecnt] = {v, w}; head[u] = ecnt++; }
// 宏生成的声明在 AST 里的位置落在宏体内部，按偏移切片只会得到宏名。
#define DECLARE_LIMIT(name, value) const int name = value;
DECLARE_LIMIT(LIMIT_A, 7)
DECLARE_LIMIT(LIMIT_B, 11)
#define DECLARE_TABLE(tag, n) int tag[n];
DECLARE_TABLE(table, 4)
inline int summarize() { return LIMIT_A + LIMIT_B + head[0] + table[0] + edges[0].w; }