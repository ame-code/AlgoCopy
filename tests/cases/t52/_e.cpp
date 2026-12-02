#include <cstdio>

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
