#include <cstdio>

// 匿名 struct/union/enum 的 typedef 在 AST 里是「匿名 TagDecl + TypedefDecl」两个声明，
// 各自切出一段互相重叠的源码文本。展开时必须只输出其中的一条语句，否则会得到
// 「'<unnamed struct> Anon' redeclared as different kind of entity」这类编译错误。
typedef struct { int v; } Anon;
typedef union { int i; float f; } Num;
typedef enum { RED, BLUE } Color;
typedef struct Tag { int w; } TagAlias;

int main() {
    Anon a{4};
    Num n;
    n.i = 7;
    Color c = BLUE;
    TagAlias t{9};
    printf("%d %d %d %d\n", a.v, n.i, (int)c, t.w);
    return 0;
}