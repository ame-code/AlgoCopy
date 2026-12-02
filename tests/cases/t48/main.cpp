#include "item.h"
#include <iostream>
#include <vector>
int main() {
  std::vector<Item> v{{3}, {1}, {2}};
  std::sort(v.begin(), v.end());
  std::map<Key, int> m;
  m[{2}] = 1;
  std::cout << v[0].v << v[1].v << v[2].v << ' ' << m.size() << std::endl;
  return 0;
}