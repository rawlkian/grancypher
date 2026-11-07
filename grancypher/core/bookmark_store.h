// Copyright 2026 Grancypher. All rights reserved.
//
// 书签树。对应旧版 BookmarkManagerWindow.cs 的树操作部分
// （ChildrenOf / IsDescendantOf / MoveBookmarkAsync / Delete）。
//
// ===========================================================================
// 最重要的约定：同级顺序 = 扁平数组里的位置
// ===========================================================================
//
// 旧版 Bookmark 没有 Order 字段。同级顺序完全由「在 settings.json 的
// Bookmarks 数组里的先后」决定，渲染时过滤：
//
//     Bookmarks.Where(x => x.ParentId == parentId)
//
// 所以「拖动重排」= 在数组里挪位置，不是改某个序号。这个约定在 JSON 里
// 完全看不出来（数组顺序就是唯一的信号），实现时搞错方向的表现是
// 「拖了没反应」或者「顺序乱跳」，而且改坏之后旧版读出来也是乱的。
//
// 由此推出的两条实现纪律：
//   1. 任何时候都不要对书签排序。ChildrenOf 必须按列表顺序返回。
//   2. 插入位置一律用「数组下标」表达，不要引入第二个顺序来源。

#ifndef GRANCYPHER_CORE_BOOKMARK_STORE_H_
#define GRANCYPHER_CORE_BOOKMARK_STORE_H_

#include <optional>
#include <string>
#include <vector>

#include "grancypher/core/app_settings.h"

namespace grancypher {

// 拖动落点。对应旧版 MoveBookmarkAsync 的三种分支。
enum class DropPosition {
  kBefore,  // 放到目标之前，成为目标的同级
  kAfter,   // 放到目标之后，成为目标的同级
  kInside,  // 放进目标文件夹（目标必须是文件夹）
};

class BookmarkStore {
 public:
  // 展开成一行。|depth| 是缩进层级，从 0 开始。
  struct Row {
    const Bookmark* bookmark = nullptr;
    int depth = 0;
  };

  // 数据体检结果。旧版数据可能被外部工具改坏（导入、手改 JSON），
  // 渲染层必须能在有环的情况下不死循环，这里额外把问题列出来。
  struct Diagnostics {
    std::vector<std::string> duplicate_ids;  // 同一个 Id 出现多次
    std::vector<std::string> orphan_ids;     // ParentId 指向不存在的书签
    std::vector<std::string> cyclic_ids;     // 父子关系成环（含其下游）

    bool IsHealthy() const {
      return duplicate_ids.empty() && orphan_ids.empty() && cyclic_ids.empty();
    }
  };

  BookmarkStore();
  explicit BookmarkStore(std::vector<Bookmark> bookmarks);

  // 写回 settings.json 时用这个。
  const std::vector<Bookmark>& bookmarks() const { return bookmarks_; }
  void Reset(std::vector<Bookmark> bookmarks);

  const Bookmark* Find(const std::string& id) const;

  // 直接子项，**保持列表顺序**。|parent_id| 为空表示顶层。
  std::vector<const Bookmark*> ChildrenOf(
      const std::optional<std::string>& parent_id) const;

  // 侧栏 / 书签栏的可见项：ShowInSidebar 为真的，保持列表顺序。
  std::vector<const Bookmark*> SidebarBookmarks() const;

  // 深度优先展开（书签管理器左栏）。带祖先集合，数据里有环也不会死循环。
  std::vector<Row> FlattenTree() const;
  // 只列文件夹（"移动到文件夹"下拉）。
  std::vector<Row> FlattenFolders() const;

  // |candidate_id| 是不是 |ancestor_id| 的后代（直接子项也算）。
  bool IsDescendantOf(const std::string& candidate_id,
                      const std::string& ancestor_id) const;

  Diagnostics Diagnose() const;

  // ---- 增删改 ----

  // 追加到列表末尾。注意末尾 = 该父级下的最后一项（因为同级按列表顺序）。
  // 成功返回新 id，失败返回空串并写 |error|。
  std::string Add(const Bookmark& draft, std::string* error);

  // 编辑。标题必填；非文件夹的地址必须是 http/https 绝对地址；
  // 改父级时拒绝移入自身或下级。
  //
  // 注意：只改 ParentId，**不改列表位置**——旧版就是这样，改完父级后
  // 该项在数组里原地不动，于是在新父级下排到它原本的相对位置上。
  bool Update(const std::string& id, const Bookmark& edited, std::string* error);

  // 删除，并级联删除其全部后代（旧版是反复扫到集合不再增长）。
  // 返回实际删掉的条数。
  size_t Remove(const std::string& id);

  // 拖动重排。规则完全对齐旧版 MoveBookmarkAsync：
  //   kInside        → 父级 = 目标，ShowInSidebar 置 false，插到目标之后
  //   kBefore/kAfter → 父级 = 目标的父级，插到目标之前 / 之后
  //
  // 拖到自己身上、或把文件夹拖进自己的后代，一律**静默忽略**（返回 false，
  // 不写 error）——旧版就是这么做的，界面上不该弹错误框。
  // 只有「找不到」和「目标不是文件夹」才写 error。
  bool Move(const std::string& source_id,
            const std::string& target_id,
            DropPosition position,
            std::string* error);

  // Floating rows reorder the flat pinned list without changing tree parents.
  bool MovePinned(const std::string& source, const std::string& target,
                  bool after, std::string* error);

 private:
  std::vector<Bookmark> bookmarks_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_BOOKMARK_STORE_H_
