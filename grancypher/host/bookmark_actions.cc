// Copyright 2026 Grancypher. All rights reserved.
//
// 书签交互动作实现。菜单项与旧版 CreateBookmarkContextMenu 一致。

#include "grancypher/host/bookmark_actions.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <memory>
#include <vector>

#include <QtCore/QSize>
#include <QtCore/QPointer>
#include <QtGui/QPainter>
#include <ElaTheme.h>
#include "grancypher/host/ui_surface.h"
#include <QtWidgets/QApplication>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyleOptionMenuItem>
#include <QtWidgets/QVBoxLayout>

#include <ElaLineEdit.h>
#include <ElaPushButton.h>
#include <ElaText.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/popup_menu.h"
#include "grancypher/host/shell_dialog.h"

namespace grancypher {
namespace {
BookmarkIconCache* g_menu_icon_cache = nullptr;

class BookmarkListMenu : public QMenu {
 public:
  using QMenu::QMenu;

 protected:
  void initStyleOption(QStyleOptionMenuItem* option,
                       const QAction* action) const override {
    QMenu::initStyleOption(option, action);
    constexpr int kIconGap = 6;
    const int icon_size = style()->pixelMetric(QStyle::PM_SmallIconSize,
                                               option, this);
    option->maxIconWidth = option->icon.isNull()
        ? 0
        : option->icon.actualSize(QSize(icon_size, icon_size)).width() + kIconGap;
  }
};

// One observer per menu tree. Bookmark copies remain valid after store edits.
class BookmarkMenuIcons : public QObject {
 public:
  explicit BookmarkMenuIcons(QMenu* menu) : QObject(menu), menu_(menu) {
    if (!g_menu_icon_cache) owned_ = std::make_unique<BookmarkIconCache>();
    cache_ = g_menu_icon_cache ? g_menu_icon_cache : owned_.get();
    token_ = cache_->AddObserver([this] { Refresh(); });
    connect(menu, &QMenu::aboutToShow, this, [this] { Refresh(); });
    connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { Refresh(); });
    ui::AttachAccentChangedHook(this, [this] { Refresh(); });
  }
  ~BookmarkMenuIcons() override { cache_->RemoveObserver(token_); }
  void Add(QAction* action, const Bookmark& bookmark) {
    entries_.push_back({action, bookmark});
    Paint(action, bookmark);
  }
 private:
  void Paint(QAction* action, const Bookmark& bookmark) {
    const qreal dpr = menu_->devicePixelRatioF();
    QPixmap pixels(qRound(20 * dpr), qRound(20 * dpr));
    pixels.setDevicePixelRatio(dpr);
    pixels.fill(Qt::transparent);
    QPainter painter(&pixels);
    cache_->Paint(&painter, QRectF(0, 0, 20, 20), bookmark, ui::Dark());
    painter.end();
    action->setIcon(QIcon(pixels));
    action->setIconVisibleInMenu(true);
  }
  void Refresh() {
    for (const auto& entry : entries_) if (entry.first) Paint(entry.first, entry.second);
  }
  QMenu* menu_;
  std::unique_ptr<BookmarkIconCache> owned_;
  BookmarkIconCache* cache_;
  int token_;
  std::vector<std::pair<QPointer<QAction>, Bookmark>> entries_;
};

QString LabelOf(const Bookmark& bookmark) {
  if (!bookmark.title.empty()) {
    return QString::fromStdString(bookmark.title);
  }
  return QString::fromStdString(bookmark.url);
}

// 把 |parent_id| 下的子项递归塞进 |menu|。
void FillFolderMenu(QMenu* menu, BookmarkStore* store,
                    const std::string& parent_id,
                    const std::function<void(const std::string&)>& navigate,
                    BookmarkMenuIcons* icons) {
  for (const Bookmark* child :
       store->ChildrenOf(std::optional<std::string>(parent_id))) {
    if (child == nullptr) {
      continue;
    }
    if (child->is_folder) {
      auto* submenu = new BookmarkListMenu(LabelOf(*child), menu);
      ui::PolishPopupMenu(submenu, true);
      FillFolderMenu(submenu, store, child->id, navigate, icons);
      if (submenu->isEmpty()) {
        submenu->addAction(QString::fromUtf8("（空）"))->setEnabled(false);
      }
      icons->Add(menu->addMenu(submenu), *child);
      continue;
    }
    const std::string url = child->url;
    QAction* action = menu->addAction(LabelOf(*child));
    icons->Add(action, *child);
    QObject::connect(action, &QAction::triggered, menu,
                     [navigate, url] {
                       if (navigate) {
                         navigate(url);
                       }
                     });
  }
}

// 菜单必须活过函数返回：popup() 是异步的，栈上的 QMenu 一出作用域就没了。
// 所以一律堆分配，收起时自己 deleteLater。
QMenu* CreateMenu(QWidget* anchor, const std::function<void()>& on_closed,
                  bool bookmark_list = false) {
  QMenu* menu = bookmark_list ? new BookmarkListMenu(anchor) : new QMenu(anchor);
  ui::PolishPopupMenu(menu, bookmark_list);
  QObject::connect(menu, &QMenu::aboutToHide, menu, [menu, on_closed] {
    if (on_closed) {
      on_closed();
    }
    menu->deleteLater();
  });
  return menu;
}

// 先把内容建完再量尺寸：固定猜一个宽度会让菜单和触发它的按钮之间留出
// 一段空气（侧栏星标之前就是按 240 猜的，实际菜单只有 180 宽）。
void PopupMeasured(QMenu* menu, const MenuPlacement& place,
                   const QPoint& fallback) {
  menu->ensurePolished();
  const QSize size = menu->sizeHint();
  const QPoint at = place ? place(size) : fallback;
  LogApp("书签菜单位置 @ " + std::to_string(at.x()) + "," +
         std::to_string(at.y()) + " " + std::to_string(size.width()) + "x" +
         std::to_string(size.height()));
  menu->popup(at);
}

// 由宿主（qt_main）注入：打开书签管理器、收藏当前页面。
std::function<void(const std::string&)> g_edit_handler;
std::function<void()> g_manager_handler;
std::function<void()> g_add_handler;
std::function<void(const std::string&, bool)> g_open_handler;

}  // namespace

void SetBookmarkMenuIconCache(BookmarkIconCache* cache) { g_menu_icon_cache = cache; }

void SetBookmarkEditHandler(std::function<void(const std::string& id)> handler) {
  g_edit_handler = std::move(handler);
}

void SetBookmarkManagerHandler(std::function<void()> handler) {
  g_manager_handler = std::move(handler);
}

void SetBookmarkAddHandler(std::function<void()> handler) {
  g_add_handler = std::move(handler);
}

void SetBookmarkOpenHandler(std::function<void(const std::string&, bool)> handler) {
  g_open_handler = std::move(handler);
}

void AddBookmarkOpenActions(QMenu* menu, BookmarkStore* store, const std::string& id) {
  const Bookmark* bookmark = store ? store->Find(id) : nullptr;
  if (!bookmark || bookmark->is_folder) return;
  for (bool popup : {true, false}) {
    auto* action = menu->addAction(QString::fromUtf8(
        popup ? "在新弹窗中打开" : "在新窗口中打开"));
    action->setEnabled(static_cast<bool>(g_open_handler));
    QObject::connect(action, &QAction::triggered, menu, [store, id, popup] {
      const Bookmark* item = store->Find(id);
      if (item && !item->is_folder && g_open_handler) g_open_handler(item->url, popup);
    });
  }
}

bool EditBookmarkDialog(QWidget* parent, Bookmark* bookmark) {
  if (bookmark == nullptr) {
    return false;
  }
  ShellDialog dialog(parent);
  dialog.setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  dialog.setIsStayTop(false);
  dialog.setWindowTitle(QString::fromUtf8(bookmark->is_folder ? "编辑文件夹"
                                                             : "编辑书签"));
  dialog.setIsFixedSize(true);
  dialog.setAppBarHeight(30);
  dialog.resize(460, 380);

  auto* root = new QVBoxLayout(&dialog);
  // 30 高的 AppBar 已由窗口边距让出，这里只留内容边距。
  root->setContentsMargins(18, 12, 18, 14);
  root->setSpacing(8);

  auto* title_edit = new ElaLineEdit(&dialog);
  title_edit->setText(QString::fromStdString(bookmark->title));
  auto* url_edit = new ElaLineEdit(&dialog);
  url_edit->setText(QString::fromStdString(bookmark->url));
  auto* text_edit = new ElaLineEdit(&dialog);
  text_edit->setText(QString::fromStdString(bookmark->icon_text));
  text_edit->setPlaceholderText(
      QString::fromUtf8("最多 4 个字；留空则用图片或标题首字"));
  auto* source_edit = new ElaLineEdit(&dialog);
  source_edit->setText(QString::fromStdString(bookmark->icon_source));
  source_edit->setPlaceholderText(
      QString::fromUtf8("本地图片路径或 http(s) 地址；留空则用首字"));
  auto* color_edit = new ElaLineEdit(&dialog);
  const QString stored_color =
      QString::fromStdString(bookmark->icon_color).trimmed();
  // #88AEE0 是旧版烤进数据的默认强调色，和空值同义，按「跟随强调色」显示。
  color_edit->setText(stored_color.compare(QLatin1String(kDefaultAccentColor),
                                           Qt::CaseInsensitive) == 0
                          ? QString()
                          : stored_color);
  color_edit->setPlaceholderText(QString::fromUtf8("留空 = 跟随强调色"));

  const auto add_row = [&](const char* label, QWidget* field) {
    root->addWidget(new ElaText(QString::fromUtf8(label), &dialog));
    root->addWidget(field);
  };
  add_row("标题", title_edit);
  if (!bookmark->is_folder) {
    add_row("地址", url_edit);
  }
  add_row("图标文字", text_edit);
  add_row("图标图片", source_edit);
  add_row("图标颜色（#RRGGBB，留空跟随强调色）", color_edit);
  root->addStretch(1);

  auto* buttons = new QWidget(&dialog);
  auto* row = new QHBoxLayout(buttons);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(8);
  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), buttons);
  auto* ok = new ElaPushButton(QString::fromUtf8("保存"), buttons);
  cancel->setMinimumWidth(110);
  ok->setMinimumWidth(110);
  row->addStretch(1);
  row->addWidget(cancel);
  row->addWidget(ok);
  root->addWidget(buttons);

  QObject::connect(cancel, &QAbstractButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(ok, &QAbstractButton::clicked, &dialog, &QDialog::accept);

  if (dialog.exec() != QDialog::Accepted) {
    return false;
  }
  const QString title = title_edit->text().trimmed();
  if (title.isEmpty()) {
    // 标题必填（BookmarkStore::Update 也会拦，但这里先拦能少一次无谓的失败）。
    return false;
  }
  bookmark->title = title.toStdString();
  if (!bookmark->is_folder) {
    bookmark->url = url_edit->text().trimmed().toStdString();
  }
  bookmark->icon_text =
      NormalizeIconText(text_edit->text().trimmed().toStdString());
  bookmark->icon_source = source_edit->text().trimmed().toStdString();
  const QString color = color_edit->text().trimmed();
  if (color.isEmpty()) {
    bookmark->icon_color.clear();
  } else if (color.size() == 7 && color.at(0) == QLatin1Char('#')) {
    bookmark->icon_color = color.toStdString();
  }
  return true;
}

void ShowBookmarkContextMenu(
    QWidget* anchor,
    const QPoint& global,
    BookmarkStore* store,
    const std::string& bookmark_id,
    const std::function<std::string()>& current_url,
    const std::function<void()>& on_changed,
    const std::function<void()>& on_closed) {
  if (store == nullptr) {
    return;
  }
  const Bookmark* found = store->Find(bookmark_id);
  if (found == nullptr) {
    return;
  }
  const bool is_folder = found->is_folder;

  QMenu* menu = CreateMenu(anchor, on_closed);
  QAction* edit = menu->addAction(QString::fromUtf8("编辑书签"));
  QObject::connect(edit, &QAction::triggered, menu,
                   [anchor, store, bookmark_id, on_changed] {
                     // 旧版「编辑书签」是打开书签管理器并选中该条，不是就地弹框。
                     if (g_edit_handler) {
                       g_edit_handler(bookmark_id);
                       return;
                     }
                     const Bookmark* existing = store->Find(bookmark_id);
                     if (existing == nullptr) {
                       return;
                     }
                     Bookmark edited = *existing;
                     if (!EditBookmarkDialog(anchor, &edited)) {
                       return;
                     }
                     std::string error;
                     if (!store->Update(bookmark_id, edited, &error)) {
                       LogApp("编辑书签失败: " + error);
                       return;
                     }
                     if (on_changed) {
                       on_changed();
                     }
                   });

  if (!is_folder) {
    const bool has_url = current_url && !current_url().empty();
    QAction* replace =
        menu->addAction(QString::fromUtf8("以当前页面替换"));
    replace->setEnabled(has_url);
    QObject::connect(replace, &QAction::triggered, menu,
                     [store, bookmark_id, current_url, on_changed] {
                       if (!current_url) {
                         return;
                       }
                       const std::string url = current_url();
                       if (url.empty()) {
                         return;
                       }
                       const Bookmark* existing = store->Find(bookmark_id);
                       if (existing == nullptr || existing->is_folder) {
                         return;
                       }
                       const std::string title = existing->title;
                       Bookmark edited = *existing;
                       edited.url = url;
                       std::string error;
                       if (!store->Update(bookmark_id, edited, &error)) {
                         LogApp("替换书签地址失败: " + error);
                         return;
                       }
                       LogApp("书签地址已替换: " + title + " → " + url);
                       if (on_changed) {
                         on_changed();
                       }
                     });
  }

  AddBookmarkOpenActions(menu, store, bookmark_id);
  QAction* hide = menu->addAction(QString::fromUtf8("从侧边栏隐藏"));
  QObject::connect(hide, &QAction::triggered, menu,
                   [store, bookmark_id, on_changed] {
                     const Bookmark* existing = store->Find(bookmark_id);
                     if (existing == nullptr) {
                       return;
                     }
                     Bookmark edited = *existing;
                     edited.show_in_sidebar = false;
                     std::string error;
                     if (!store->Update(bookmark_id, edited, &error)) {
                       LogApp("隐藏书签失败: " + error);
                       return;
                     }
                     if (on_changed) {
                       on_changed();
                     }
                   });

  menu->addSeparator();
  QAction* remove = menu->addAction(QString::fromUtf8("删除书签"));
  QObject::connect(remove, &QAction::triggered, menu,
                   [store, bookmark_id, on_changed] {
                     const Bookmark* existing = store->Find(bookmark_id);
                     if (existing == nullptr) {
                       return;
                     }
                     // Remove 之后这个指针就野了，标题先拷出来。
                     const std::string title = existing->title;
                     store->Remove(bookmark_id);
                     LogApp("已删除书签: " + title);
                     if (on_changed) {
                       on_changed();
                     }
                   });

  menu->popup(global);
}

void ShowBookmarkFolderMenu(
    QWidget* anchor,
    const QPoint& global,
    BookmarkStore* store,
    const std::string& folder_id,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed) {
  ShowBookmarkFolderMenu(
      anchor, [global](const QSize&) { return global; }, store, folder_id,
      navigate, on_closed);
}

void ShowBookmarkFolderMenu(
    QWidget* anchor,
    const MenuPlacement& place,
    BookmarkStore* store,
    const std::string& folder_id,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed) {
  if (store == nullptr) {
    return;
  }
  QMenu* menu = CreateMenu(anchor, on_closed, true);
  auto* icons = new BookmarkMenuIcons(menu);
  FillFolderMenu(menu, store, folder_id, navigate, icons);
  if (menu->isEmpty()) {
    menu->addAction(QString::fromUtf8("（空文件夹）"))->setEnabled(false);
  }
  PopupMeasured(menu, place, QPoint());
}

void ShowBookmarkOverflowMenu(
    QWidget* anchor,
    const QPoint& global,
    BookmarkStore* store,
    int skip,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed) {
  ShowBookmarkOverflowMenu(anchor, [global](const QSize&) { return global; },
                           store, skip, navigate, on_closed);
}

void ShowBookmarkOverflowMenu(
    QWidget* anchor,
    const MenuPlacement& place,
    BookmarkStore* store,
    int skip,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed) {
  if (store == nullptr) {
    return;
  }
  QMenu* menu = CreateMenu(anchor, on_closed, true);
  // 星标菜单既是「没铺下的书签」入口，也是新建书签的入口；旧版这里
  // 有「收藏当前页面」，漏掉的话侧栏模式只能靠快捷键加书签。
  if (g_add_handler) {
    QAction* add = menu->addAction(QString::fromUtf8("收藏当前页面"));
    QObject::connect(add, &QAction::triggered, menu, [] {
      if (g_add_handler) {
        g_add_handler();
      }
    });
    menu->addSeparator();
  }
  bool listed = false;
  auto* icons = new BookmarkMenuIcons(menu);
  int listed_count = 0;
  const std::vector<const Bookmark*> pinned = store->SidebarBookmarks();
  for (int index = std::max(0, skip);
       index < static_cast<int>(pinned.size()); ++index) {
    const Bookmark* bookmark = pinned[static_cast<size_t>(index)];
    if (bookmark == nullptr) {
      continue;
    }
    if (bookmark->is_folder) {
      auto* submenu = new BookmarkListMenu(LabelOf(*bookmark), menu);
      ui::PolishPopupMenu(submenu, true);
      FillFolderMenu(submenu, store, bookmark->id, navigate, icons);
      if (submenu->isEmpty()) {
        submenu->addAction(QString::fromUtf8("（空）"))->setEnabled(false);
      }
      icons->Add(menu->addMenu(submenu), *bookmark);
      listed = true;
      ++listed_count;
      continue;
    }
    const std::string url = bookmark->url;
    QAction* action = menu->addAction(LabelOf(*bookmark));
    icons->Add(action, *bookmark);
    QObject::connect(action, &QAction::triggered, menu,
                     [navigate, url] {
                       if (navigate) {
                         navigate(url);
                       }
                     });
    listed = true;
    ++listed_count;
  }
  if (!listed) {
    menu->addAction(QString::fromUtf8("没有更多书签"))->setEnabled(false);
  }
  LogApp("书签菜单: 收藏入口=" + std::to_string(g_add_handler ? 1 : 0) +
         "，列出 " + std::to_string(listed_count) + " 条，管理入口=" +
         std::to_string(g_manager_handler ? 1 : 0));
  if (g_manager_handler) {
    menu->addSeparator();
    QAction* manager = menu->addAction(QString::fromUtf8("管理书签…"));
    QObject::connect(manager, &QAction::triggered, menu, [] {
      if (g_manager_handler) {
        g_manager_handler();
      }
    });
  }
  PopupMeasured(menu, place, QPoint());
}

}  // namespace grancypher
