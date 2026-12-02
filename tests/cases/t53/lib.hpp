// 类型定义不再无条件成根：下面这些没人引用的类型应当整段消失，
// 只有 main 真正用到的 Used 留在展开结果里。
struct Unused { int a; };

struct Used { int b; };

class NeverConstructed {
public:
    int helper() const { return 1; }
};

enum OldColor { OLD_RED, OLD_BLUE };

union UnusedUnion { int i; float f; };

using UnusedAlias = Unused;

template <class T>
struct UnusedTemplate { T value; };