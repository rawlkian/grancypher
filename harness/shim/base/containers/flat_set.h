// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base::flat_set。
//
// 真实实现是排序 vector（内存紧凑、遍历快）；这里直接用 std::set 顶上。
// 对 core 模块来说唯一的语义要求是「去重 + 有序」，两者一致。

#ifndef GC_SHIM_BASE_CONTAINERS_FLAT_SET_H_
#define GC_SHIM_BASE_CONTAINERS_FLAT_SET_H_

#include <set>
#include <string>

namespace base {

template <typename Key,
          typename Compare = std::less<Key>,
          typename Allocator = std::allocator<Key>>
class flat_set : public std::set<Key, Compare, Allocator> {
 public:
  using std::set<Key, Compare, Allocator>::set;
};

}  // namespace base

#endif  // GC_SHIM_BASE_CONTAINERS_FLAT_SET_H_
