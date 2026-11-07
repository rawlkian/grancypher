// Copyright 2026 Grancypher. All rights reserved.
//
// 书签管理器窗口（C8）。对应旧版 BookmarkManagerWindow.cs + .TextIcons.cs。
//
// ===========================================================================
// 为什么是「树 + 右侧编辑区」而不是分页
// ===========================================================================
//
// 旧版就是这个结构：左边 230 宽的树（缩进 15、行高 32、图标 14），右边是
// 名称 / 网址 / 图标 / 所属文件夹 / 显示在侧边栏 / 保存 / 删除。这里固定
// 左右排，窗口也固定 820×600：这个尺寸刚好放下全部控件，缩放只会拉出
// 空白，所以既不响应拖拽缩放，也没有最大化按钮。
//
// ===========================================================================
// 草稿（draft）
// ===========================================================================
//
// 旧版点「新建书签」不立刻写进 settings.Bookmarks，而是先放进 _drafts，
// 保存时才 Add。这样取消/切走不会在数据里留下一条「新书签」。
// 这里照做：drafts_ 里放 id 形如 "draft:1" 的 Bookmark，保存时走
// BookmarkStore::Add（它会生成真正的 id），然后把草稿删掉。
//
// 注意：drafts_ 是 vector，push_back 会让旧指针失效——**一律按 id 查**，
// 不要缓存 Bookmark*。
//
// ===========================================================================
// 图标编辑
// ===========================================================================
//
// 图标优先级：图标文字 > 图片 > 文件夹 > 标题首字（见 bookmark_visuals.h）。
// 「自定义文字图标…」弹一个小对话框：最多 4 个字 + 7 个强调色预设 + 自选颜色，
// 同时给 84 / 24 / 16 三个尺寸的预览——和旧版一致（旧版还有 16 与 24 两档，
// 用来确认小尺寸下还认得出）。
//
// 「选择本地图标文件…」会把文件**复制**到
// %LOCALAPPDATA%\Grancypher\BookmarkIcons\<uuid>.<ext>，再把 IconSource 写成
// file:// URL。旧版也是复制，不引用原路径——否则用户删了原图书签就变首字。

#ifndef GRANCYPHER_HOST_BOOKMARK_MANAGER_H_
#define GRANCYPHER_HOST_BOOKMARK_MANAGER_H_

#include <functional>
#include <string>
#include <vector>

#include <ElaDialog.h>
#include <QIcon>
#include <QPoint>

#include "grancypher/core/app_settings.h"

class QLabel;
class QPaintEvent;
class QSplitter;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;
class ElaCheckBox;
class ElaComboBox;
class ElaLineEdit;
class ElaPushButton;
class ElaText;

namespace grancypher {

class BookmarkIconCache;
class BookmarkStore;

class BookmarkManagerWindow : public ElaDialog {
 public:
  BookmarkManagerWindow(QWidget* parent,
                        BookmarkStore* store,
                        AppSettings* settings,
                        BookmarkIconCache* icons);
  ~BookmarkManagerWindow() override;

  // 书签真的被改动之后调。调用方负责落盘 + 重建书签栏。
  void SetChangedCallback(std::function<void()> callback);

  // 重建树与「所属文件夹」下拉，尽量保持当前选中项。
  void Reload();

  // 选中某条书签（「编辑书签」右键进来的路径）。
  void SelectBookmark(const std::string& id);

  // 独立对话框新建书签 / 文件夹，确认后写入数据。
  void BeginNew(bool folder);

  // 带标题和地址打开独立的新建对话框。
  void BeginNewBookmark(const std::string& title, const std::string& url);

  // 自检：无鼠标环境下逐条走一遍选中 / 草稿 / 预览 / 拖动排序，结果写日志。
  // 只在 GRANCYPHER_BM_SELFTEST 打开时由 qt_main 调用，正常运行不会触发。
  void RunSelfTest();

  // 打开「自定义文字图标…」对话框。它是模态的，正常由按钮触发；
  // 这里暴露出来只是为了无鼠标环境下截图核对版式。
  void OpenTextIconEditor();

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  void CreateBookmark(bool folder, const std::string& title, const std::string& url);
  // 仅供旧草稿回归自检使用，不连接界面新建入口。
  void BeginDraft(bool folder);
  void BeginDraftBookmark(const std::string& title, const std::string& url);
  void BuildUi();
  void RebuildFolderCombo();
  void RefreshRowIcons();
  void Select(const std::string& id);
  // 按 selected_id_ 把数据灌进编辑区。**不**做 CaptureDraft——
  // 新建草稿时若先 CaptureDraft，会把编辑区里上一个书签的内容写进新草稿，
  // 把「新书签」这个默认标题覆盖掉。
  void FillEditor();
  void CaptureDraft();
  void Save();
  void Delete();
  void UpdatePreview();
  void SetEditorEnabled(bool enabled);
  void EditTextIcon();
  void BrowseIcon();
  // 拖动落点：|kind| 0=之前 1=之后 2=文件夹内部；|target| 为空 = 顶层末尾。
  void HandleDrop(const std::string& source,
                  const std::string& target,
                  int kind);
  void ShowRowMenu(const QPoint& position);

  QIcon IconFor(const Bookmark& bookmark) const;
  QTreeWidgetItem* FindItem(const std::string& id) const;
  const Bookmark* Current() const;
  Bookmark* DraftById(const std::string& id);
  bool IsDark() const;

  BookmarkStore* store_ = nullptr;
  AppSettings* settings_ = nullptr;
  BookmarkIconCache* icons_ = nullptr;
  std::function<void()> on_changed_;
  int icon_observer_ = 0;

  QSplitter* splitter_ = nullptr;
  QTreeWidget* tree_ = nullptr;
  QWidget* root_drop_ = nullptr;

  ElaText* url_label_ = nullptr;
  ElaLineEdit* title_edit_ = nullptr;
  ElaLineEdit* url_edit_ = nullptr;
  ElaLineEdit* icon_edit_ = nullptr;
  ElaComboBox* folder_combo_ = nullptr;
  ElaCheckBox* sidebar_check_ = nullptr;
  QLabel* preview_ = nullptr;
  ElaText* hint_ = nullptr;
  ElaPushButton* save_button_ = nullptr;
  ElaPushButton* delete_button_ = nullptr;
  ElaPushButton* browse_button_ = nullptr;
  ElaPushButton* custom_icon_button_ = nullptr;
  ElaPushButton* default_icon_button_ = nullptr;

  std::vector<Bookmark> drafts_;
  int next_draft_ = 1;
  std::string selected_id_;
  bool loading_ = false;
  QString icon_text_;
  QString icon_color_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BOOKMARK_MANAGER_H_
