// Copyright 2026 Grancypher. All rights reserved.
//
// 书签管理器窗口实现。设计说明见头文件。

#include "grancypher/host/bookmark_manager.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSize>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtCore/QMimeData>
#include <QtGui/QDrag>
#include <QtCore/QUrl>
#include <QtCore/QUuid>
#include <QtGui/QColor>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>
#include <QtGui/QScreen>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QTreeWidgetItem>
#include <QtWidgets/QVBoxLayout>

#include <ElaCheckBox.h>
#include <ElaComboBox.h>
#include <ElaLineEdit.h>
#include <ElaPushButton.h>
#include <ElaScrollArea.h>
#include <ElaText.h>
#include <ElaTheme.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/bookmark_add_dialog.h"
#include "grancypher/host/accent_swatch.h"
#include "grancypher/host/accent_color_dialog.h"
#include "grancypher/host/bookmark_actions.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/popup_menu.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/system_cursor_splitter.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {
namespace {

// 与设置对话框一致的字号。ElaText 的默认像素是 28，不显式指定会大得离谱。
constexpr int kLabelPixelSize = 13;
constexpr int kHintPixelSize = 12;

// 图标预览槽在没有图标时画虚线框，不然那块区域看起来像「丢了控件」。
// 颜色随主题走，深色主题下不会留一圈浅蓝虚线。
QString PreviewPlaceholderStyle() {
  QColor line = ui::Role(ElaThemeType::BasicBorderDeep);
  line.setAlpha(ui::Dark() ? 170 : 200);
  return QString("QLabel{border:1px dashed %1;border-radius:5px;}")
      .arg(line.name(QColor::HexArgb));
}

QString ErrorTextStyle() {
  return QString("color:%1;")
      .arg(ui::Role(ElaThemeType::StatusDanger).name(QColor::HexArgb));
}

// 旧版 AccentPalette.Presets，顺序与色值都照抄。
struct AccentPreset {
  const char* name;
  const char* hex;
};

const AccentPreset kAccentPresets[] = {
    {"珊瑚红", "#E58E9C"},   {"蜜桃橙", "#E8AD7C"}, {"柠檬黄", "#D8C66A"},
    {"薄荷绿", "#8DBE9B"},   {"晴海青", "#7FBFC4"}, {"晴空蓝", "#88AEE0"},
    {"薰衣草紫", "#B29BD6"},
};

// 放下一律回「没接受」。书签是 BookmarkStore 自己搬的，模型从没做过
// dropMimeData，所以 QAbstractItemView 的 dropEventMoved 标记始终是 false；
// 这时只要 QAbstractItemView::startDrag() 看到 drag->exec() 返回 MoveAction，
// 它就会替模型收尾：clearOrRemove() → model->removeRows(当前选区)。而 HandleDrop
// 成功后会 Reload()，Reload() 末尾 setCurrentItem() 在 SingleSelection 下等于
// 把刚放下的那一行重新选中 —— 于是那一次 removeRows 正好删掉它：书签还在
// bookmarks.json 里，左边的行却没了（旧写法下探针量到同一拖的收尾行数是 4）。
// 落在空白处和顶层条上的无操作同样删行。ignore() 让 exec() 返回 IgnoreAction，
// 这条收尾路径根本不会走；拖回自己那一格不用管，Qt 的 droppingOnItself 在
// dropEvent 之前就把这一放挡掉了。
void IgnoreDrop(QDropEvent* event) { event->ignore(); }

// 数一遍树里有多少行。只给拖放日志用：日志里「行数」少了就是 Qt 把行删了。
int CountTreeRows(QTreeWidget* tree) {
  int total = 0;
  std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* parent) {
    const int count = parent == nullptr ? tree->topLevelItemCount()
                                        : parent->childCount();
    for (int index = 0; index < count; ++index) {
      ++total;
      walk(parent == nullptr ? tree->topLevelItem(index)
                             : parent->child(index));
    }
  };
  walk(nullptr);
  return total;
}

// 排查用：GRANCYPHER_LOG_BM_ROWS=1 时把每一行在窗口客户端里的位置（Qt 逻辑
// 像素）打进日志。探针要靠它算出鼠标该落在哪，坐标要先乘窗口缩放。
bool RowLogEnabled() {
  static const bool enabled = qEnvironmentVariableIsSet("GRANCYPHER_LOG_BM_ROWS");
  return enabled;
}

void LogRowGeometry(QTreeWidget* tree, QWidget* window) {
  if (!RowLogEnabled() || tree == nullptr || window == nullptr) {
    return;
  }
  std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* parent) {
    const int count = parent == nullptr ? tree->topLevelItemCount()
                                        : parent->childCount();
    for (int index = 0; index < count; ++index) {
      QTreeWidgetItem* item =
          parent == nullptr ? tree->topLevelItem(index) : parent->child(index);
      if (item == nullptr) {
        continue;
      }
      const QRect row = tree->visualRect(tree->indexFromItem(item));
      const QPoint top_left = tree->viewport()->mapTo(window, row.topLeft());
      LogApp("[bm] 行 " + item->data(0, Qt::UserRole).toString().toStdString() +
             " @ " + std::to_string(top_left.x()) + "," +
             std::to_string(top_left.y()) + " " + std::to_string(row.width()) +
             "x" + std::to_string(row.height()));
      walk(item);
    }
  };
  walk(nullptr);
}

// 树：拖拽时记下被拖的 id，放下时把 (source, target, 位置) 交给上层。
// 位置 0=目标之前 1=目标之后 2=目标内部（文件夹）。
class BookmarkTree : public QTreeWidget {
 public:
  explicit BookmarkTree(QWidget* parent) : QTreeWidget(parent) {}

  std::function<void(const QString&, const QString&, int)> on_drop;

  QString dragged_id() const { return dragged_id_; }

 protected:
  void startDrag(Qt::DropActions actions) override {
    QTreeWidgetItem* item = currentItem();
    dragged_id_ =
        item == nullptr ? QString() : item->data(0, Qt::UserRole).toString();
    if (item != nullptr && !dragged_id_.startsWith("draft:")) {
      QMimeData* data = mimeData(selectedItems());
      if (!data) data = new QMimeData();
      data->setText(dragged_id_);
      QDrag drag(this); drag.setMimeData(data); drag.exec(actions);
    } else {
      QTreeWidget::startDrag(actions);
    }
    if (!dragged_id_.isEmpty()) {
      // Qt 自己那套收尾（clearOrRemove）就跑在上面那句话里，回到这里的行数
      // 才是这一拖的最终结果。
      LogApp("[bm] 拖放收尾后行数=" + std::to_string(CountTreeRows(this)) +
             " 源=" + dragged_id_.toStdString());
    }
    dragged_id_.clear();
  }

  void dropEvent(QDropEvent* event) override {
    const QString source = dragged_id();
    if (source.isEmpty() || !on_drop) {
      event->ignore();
      return;
    }
    QTreeWidgetItem* target = itemAt(event->position().toPoint());
    if (target == nullptr) {
      // 空白处 = 移到顶层末尾。
      on_drop(source, QString(), 1);
      IgnoreDrop(event);
      return;
    }
    int kind = 1;
    switch (dropIndicatorPosition()) {
      case QAbstractItemView::AboveItem:
        kind = 0;
        break;
      case QAbstractItemView::OnItem:
        kind = 2;
        break;
      case QAbstractItemView::BelowItem:
      default:
        kind = 1;
        break;
    }
    on_drop(source, target->data(0, Qt::UserRole).toString(), kind);
    IgnoreDrop(event);
  }

 private:
  QString dragged_id_;
};

// 列表底部的「顶层」投放条（旧版也有，用来把书签拖回根级）。
class RootDropBar : public QFrame {
 public:
  explicit RootDropBar(QWidget* parent) : QFrame(parent) {
    setAcceptDrops(true);
    setFixedHeight(30);
    setObjectName(QString::fromUtf8("RootDropBar"));
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 5, 10, 5);
    layout->addWidget(new QLabel(QString::fromUtf8("顶层"), this));
    ApplySkin();
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this](ElaThemeType::ThemeMode) { ApplySkin(); });
    ui::AttachAccentChangedHook(this, [this] { ApplySkin(); });
  }

  void ApplySkin() {
    // 投放条的底色跟强调色走，边框跟主题走；以前写死蓝灰，换强调色后
    // 只有这一条还保持旧皮肤。
    QColor fill = ui::Role(ElaThemeType::PrimaryNormal);
    fill.setAlpha(ui::Dark() ? 34 : 26);
    QColor line = ui::Role(ElaThemeType::BasicBorder);
    line.setAlpha(ui::Dark() ? 90 : 60);
    setStyleSheet(
        QString("QFrame#RootDropBar{background:%1;"
                "border-top:1px solid %2;}")
            .arg(fill.name(QColor::HexArgb), line.name(QColor::HexArgb)));
  }

  std::function<bool()> can_drop;
  std::function<void()> on_drop;

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override {
    if (can_drop && can_drop()) {
      event->acceptProposedAction();
    }
  }

  void dropEvent(QDropEvent* event) override {
    if (on_drop) {
      on_drop();
    }
    // 理由同 BookmarkTree：真正搬数据的是 BookmarkStore::Move，Qt 这边没做过
    // dropMimeData，接受它就会换来一次 clearOrRemove() 删行。
    IgnoreDrop(event);
  }
};

QPixmap RenderIcon(BookmarkIconCache* icons, const Bookmark& bookmark, int side,
                   bool dark, double ratio) {
  QPixmap pixmap(static_cast<int>(side * ratio), static_cast<int>(side * ratio));
  pixmap.fill(Qt::transparent);
  pixmap.setDevicePixelRatio(ratio);
  if (icons == nullptr) {
    return pixmap;
  }
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing, true);
  icons->Paint(&painter, QRectF(0, 0, side, side), bookmark, dark);
  painter.end();
  return pixmap;
}

}  // namespace

BookmarkManagerWindow::BookmarkManagerWindow(QWidget* parent,
                                             BookmarkStore* store,
                                             AppSettings* settings,
                                             BookmarkIconCache* icons)
    : ElaDialog(parent), store_(store), settings_(settings), icons_(icons) {
  setWindowTitle(QString::fromUtf8("Grancypher · 书签管理器"));
  setAppBarHeight(30);
  // 和设置页同一组按钮：最小化、最大化、关闭。双栏布局靠最小尺寸兜住，
  // 放大只是多出空白，但那是用户自己的选择，不该由布局替他关掉缩放。
  setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                       ElaAppBarType::MaximizeButtonHint |
                       ElaAppBarType::CloseButtonHint);
  setIsStayTop(false);
  // 和主窗口、设置页同一套表面与材质；透明度也进同步表，否则缩小窗口
  // 透明度时这扇窗是唯一不跟着变的那块。
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  grancypher::EnsureShellBackdrop(this);
  grancypher::TrackWindowOpacity(this);
  grancypher::ApplyWindowOpacity(
      this, settings_ != nullptr ? settings_->window_opacity : 1.0);
  // 最小尺寸 = 「双栏全部控件放得下」的下限：820×600 下左树 230、右栏约 590，
  // 表单和三个图标按钮各排一行正好。Qt 不会让窗口缩到布局下限以下，所以这个值
  // 就是「再小要开始挤控件」的真下限（探针里请求 520 宽被顶回 820 是实测）。
  // 边缘拖拽和最大化留着（和设置页一致），放大多出的是空白而不是残缺布局。
  // 核对尺寸别拿外层矩形当 Qt 尺寸：实测这扇自绘边框窗的 GetWindowRect /
  // GetClientRect / DWM 边界三者相同，且都比这里的逻辑宽度×缩放多约 30 物理像素，
  // 所以探针按外壳自己打的尺寸日志核对钳位，外层只做一致性检查。
  setIsFixedSize(false);
  setMinimumSize(820, 600);
  resize(820, 600);

  if (parent != nullptr) {
    const QRect parent_rect = parent->frameGeometry();
    const QRect available =
        parent->screen() != nullptr ? parent->screen()->availableGeometry()
                                    : QRect(0, 0, 1920, 1080);
    const QSize size = this->size();
    int x = parent_rect.x() + (parent_rect.width() - size.width()) / 2;
    int y = parent_rect.y() + (parent_rect.height() - size.height()) / 2;
    x = std::clamp(x, available.left(),
                   std::max(available.left(), available.right() - size.width() + 1));
    y = std::clamp(y, available.top(),
                   std::max(available.top(), available.bottom() - size.height() + 1));
    move(x, y);
  }

  BuildUi();
  Reload();
  if (icons_ != nullptr) {
    icon_observer_ = icons_->AddObserver([this] { RefreshRowIcons(); });
  }
}

BookmarkManagerWindow::~BookmarkManagerWindow() {
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
  }
}

void BookmarkManagerWindow::SetChangedCallback(std::function<void()> callback) {
  on_changed_ = std::move(callback);
}

bool BookmarkManagerWindow::IsDark() const {
  return eTheme != nullptr && eTheme->getThemeMode() == ElaThemeType::Dark;
}

const Bookmark* BookmarkManagerWindow::Current() const {
  if (store_ != nullptr && !selected_id_.empty()) {
    if (const Bookmark* found = store_->Find(selected_id_)) {
      return found;
    }
  }
  for (const Bookmark& draft : drafts_) {
    if (draft.id == selected_id_) {
      return &draft;
    }
  }
  return nullptr;
}

Bookmark* BookmarkManagerWindow::DraftById(const std::string& id) {
  for (Bookmark& draft : drafts_) {
    if (draft.id == id) {
      return &draft;
    }
  }
  return nullptr;
}

QIcon BookmarkManagerWindow::IconFor(const Bookmark& bookmark) const {
  return QIcon(RenderIcon(icons_, bookmark, 14, IsDark(), devicePixelRatioF()));
}

QTreeWidgetItem* BookmarkManagerWindow::FindItem(const std::string& id) const {
  if (tree_ == nullptr || id.empty()) {
    return nullptr;
  }
  const QString wanted = QString::fromStdString(id);
  // QTreeWidgetItem 没有 nextSibling()，只能按父项的 child(i) 遍历。
  std::function<QTreeWidgetItem*(QTreeWidgetItem*)> walk =
      [&](QTreeWidgetItem* parent) -> QTreeWidgetItem* {
    const int count = parent == nullptr ? tree_->topLevelItemCount()
                                        : parent->childCount();
    for (int index = 0; index < count; ++index) {
      QTreeWidgetItem* item =
          parent == nullptr ? tree_->topLevelItem(index) : parent->child(index);
      if (item == nullptr) {
        continue;
      }
      if (item->data(0, Qt::UserRole).toString() == wanted) {
        return item;
      }
      if (QTreeWidgetItem* found = walk(item)) {
        return found;
      }
    }
    return nullptr;
  };
  return walk(nullptr);
}

void BookmarkManagerWindow::BuildUi() {
  auto* root = new QVBoxLayout(this);
  // AppBar 的高度已经由窗口边距让出来了，这里只留 10 的呼吸，
  // 别再叠一层 30——上一版就是这么堆出 40px 顶部空条的。
  root->setContentsMargins(12, 8, 12, 10);
  root->setSpacing(8);

  auto* toolbar = new QWidget(this);
  auto* toolbar_row = new QHBoxLayout(toolbar);
  toolbar_row->setContentsMargins(0, 0, 0, 0);
  toolbar_row->setSpacing(8);
  auto* heading = new ElaText(QString::fromUtf8("书签管理"), toolbar);
  heading->setTextPixelSize(17);
  heading->setIsBold(true);
  toolbar_row->addWidget(heading);
  toolbar_row->addSpacing(6);
  auto* add_bookmark = new ElaPushButton(QString::fromUtf8("新建书签"), toolbar);
  auto* add_folder = new ElaPushButton(QString::fromUtf8("新建文件夹"), toolbar);
  add_bookmark->setMinimumWidth(96);
  add_folder->setMinimumWidth(106);
  toolbar_row->addWidget(add_bookmark);
  toolbar_row->addWidget(add_folder);
  toolbar_row->addStretch(1);
  root->addWidget(toolbar);

  splitter_ = new SystemCursorSplitter(Qt::Horizontal, this);
  splitter_->setChildrenCollapsible(false);
  root->addWidget(splitter_, 1);

  auto* left = new QWidget(splitter_);
  left->setMinimumWidth(170);
  // 树和编辑区都画在窗口那一层表面上：材质模式下不能各自铺不透明的
  // 主题色，否则标题栏和列表之间会裂成两块（Mica 下尤其明显）。
  left->setAutoFillBackground(false);
  left->setAttribute(Qt::WA_TranslucentBackground, true);
  auto* left_column = new QVBoxLayout(left);
  left_column->setContentsMargins(0, 0, 0, 0);
  left_column->setSpacing(0);

  auto* tree = new BookmarkTree(left);
  tree_ = tree;
  tree->setHeaderHidden(true);
  tree->setRootIsDecorated(false);
  tree->setIndentation(14);
  tree->setUniformRowHeights(true);
  tree->setSelectionMode(QAbstractItemView::SingleSelection);
  tree->setDragEnabled(true);
  tree->setAcceptDrops(true);
  tree->setDropIndicatorShown(true);
  tree->setDragDropMode(QAbstractItemView::DragDrop);
  tree->setDefaultDropAction(Qt::MoveAction);
  tree->setContextMenuPolicy(Qt::CustomContextMenu);
  tree->setFrameShape(QFrame::NoFrame);
  tree->setStyleSheet("QTreeWidget{background:transparent;border:none;}");
  if (tree->viewport() != nullptr) {
    tree->viewport()->setAutoFillBackground(false);
    tree->viewport()->setAttribute(Qt::WA_TranslucentBackground, true);
  }
  tree->on_drop = [this](const QString& source, const QString& target, int kind) {
    HandleDrop(source.toStdString(), target.toStdString(), kind);
  };
  left_column->addWidget(tree, 1);

  auto* root_bar = new RootDropBar(left);
  root_bar->can_drop = [this] {
    auto* bookmark_tree = static_cast<BookmarkTree*>(tree_);
    return bookmark_tree != nullptr && !bookmark_tree->dragged_id().isEmpty();
  };
  root_bar->on_drop = [this] {
    auto* bookmark_tree = static_cast<BookmarkTree*>(tree_);
    if (bookmark_tree != nullptr) {
      HandleDrop(bookmark_tree->dragged_id().toStdString(), std::string(), 1);
    }
  };
  root_drop_ = root_bar;
  left_column->addWidget(root_bar);

  splitter_->addWidget(left);

  auto* scroll = new ElaScrollArea(splitter_);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  // 编辑区下限：图标按钮那一排（预览 + 三个 70 宽按钮）和表单标签都
  // 要放得下；低于这个宽度标签会折行。分隔条也不允许再把右栏拖窄。
  scroll->setMinimumWidth(380);
  auto* editor = new QWidget(scroll);
  // QScrollArea 会强制把内容控件设成 autoFillBackground，得在 setWidget
  // 之前挡掉，编辑区才能和窗口共用同一层表面。
  editor->setAutoFillBackground(false);
  editor->setAttribute(Qt::WA_TranslucentBackground, true);
  // 标签在左、输入框在右，窄窗口时 QFormLayout 会把标签折到输入框上方。
  // 之前一列到底（标签一行 + 输入框一行），右侧用不到一半高度就空了。
  auto* form = new QFormLayout(editor);
  form->setContentsMargins(16, 16, 16, 16);
  form->setHorizontalSpacing(14);
  form->setVerticalSpacing(12);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

  const auto label = [editor](const char* text) {
    // ElaText 默认 28px，必须显式指定，否则标签比输入框还高。
    return new ElaText(QString::fromUtf8(text), kLabelPixelSize, editor);
  };

  title_edit_ = new ElaLineEdit(editor);
  form->addRow(label("名称"), title_edit_);

  url_edit_ = new ElaLineEdit(editor);
  url_edit_->setPlaceholderText(QString::fromUtf8("https://…"));
  url_label_ = label("网址");
  form->addRow(url_label_, url_edit_);

  icon_edit_ = new ElaLineEdit(editor);
  icon_edit_->setPlaceholderText(
      QString::fromUtf8("http(s) 地址或本地文件；留空则用首字图标"));
  form->addRow(label("图标"), icon_edit_);

  // 预览 + 三个图标按钮并成一行，省掉原来「三个整宽按钮」的三行高度。
  // 预览不再占用独立文字说明，文字图标的内容放进 tooltip。
  auto* icon_row = new QWidget(editor);
  auto* icon_layout = new QHBoxLayout(icon_row);
  icon_layout->setContentsMargins(0, 0, 0, 0);
  icon_layout->setSpacing(6);
  preview_ = new QLabel(icon_row);
  preview_->setFixedSize(36, 36);
  preview_->setAlignment(Qt::AlignCenter);
  // 没有图标时画个虚线空槽，否则这块区域会整个「消失」，看不出有预览位。
  preview_->setStyleSheet(PreviewPlaceholderStyle());
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, preview_,
                   [this](ElaThemeType::ThemeMode) {
                     if (preview_ != nullptr) {
                       preview_->setStyleSheet(PreviewPlaceholderStyle());
                     }
                   });
  browse_button_ = new ElaPushButton(QString::fromUtf8("本地文件…"), icon_row);
  custom_icon_button_ = new ElaPushButton(QString::fromUtf8("文字图标…"), icon_row);
  default_icon_button_ = new ElaPushButton(QString::fromUtf8("默认图标"), icon_row);
  for (ElaPushButton* button :
       {browse_button_, custom_icon_button_, default_icon_button_}) {
    button->setMinimumHeight(28);
    // 「本地文件…」是五个字宽；70 会把首字裁掉（窄窗口尤其明显）。
    button->setMinimumWidth(96);
  }
  icon_layout->addWidget(preview_);
  icon_layout->addSpacing(2);
  icon_layout->addWidget(browse_button_);
  icon_layout->addWidget(custom_icon_button_);
  icon_layout->addWidget(default_icon_button_);
  icon_layout->addStretch(1);
  form->addRow(label("预览"), icon_row);

  // 文件夹和「显示在侧边栏」同排：这两个都是低频选项，各占一行太浪费。
  auto* folder_row = new QWidget(editor);
  auto* folder_layout = new QHBoxLayout(folder_row);
  folder_layout->setContentsMargins(0, 0, 0, 0);
  folder_layout->setSpacing(10);
  folder_combo_ = new ElaComboBox(folder_row);
  sidebar_check_ = new ElaCheckBox(QString::fromUtf8("显示在侧栏"), folder_row);
  folder_layout->addWidget(folder_combo_, 1);
  form->addRow(label("文件夹"), folder_row);
  form->addRow(QString(), sidebar_check_);

  auto* actions = new QWidget(editor);
  auto* actions_row = new QHBoxLayout(actions);
  actions_row->setContentsMargins(0, 12, 0, 0);
  actions_row->setSpacing(8);
  save_button_ = new ElaPushButton(QString::fromUtf8("保存修改"), actions);
  delete_button_ = new ElaPushButton(QString::fromUtf8("删除"), actions);
  save_button_->setMinimumWidth(110);
  delete_button_->setMinimumWidth(90);
  actions_row->addWidget(delete_button_);
  actions_row->addStretch(1);
  actions_row->addWidget(save_button_);
  save_button_->setDefault(true);
  form->addRow(QString(), actions);

  hint_ = new ElaText(QString(), kHintPixelSize, editor);
  hint_->setWordWrap(true);
  hint_->setStyleSheet(ErrorTextStyle());
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, hint_,
                   [this](ElaThemeType::ThemeMode) {
                     if (hint_ != nullptr) {
                       hint_->setStyleSheet(ErrorTextStyle());
                     }
                   });
  form->addRow(hint_);

  scroll->setWidget(editor);
  // QScrollArea::setWidget 会把内容控件重新设成不透明；这里再关一次，
  // 并让滚动区自身透明，材质才会从窗口表面透上来。
  editor->setAutoFillBackground(false);
  ui::MakeScrollTransparent(scroll);
  splitter_->addWidget(scroll);
  splitter_->setStretchFactor(0, 0);
  splitter_->setStretchFactor(1, 1);
  splitter_->setSizes({230, 590});

  // CEF 的 BookmarkModel 只在启动时读原生文件，运行中不会重读；改完书签
  // 要重启程序，扩展才能看到新树。边界说明放在窗口最底下，不抢首屏。
  auto* mirror_hint = new ElaText(
      QString::fromUtf8("扩展通过原生书签接口读取；"
                        "这里的修改需重启程序后才会同步给扩展。"),
      kHintPixelSize, this);
  mirror_hint->setTextStyle(ElaTextType::Caption);
  root->addWidget(mirror_hint);

  QObject::connect(add_bookmark, &QAbstractButton::clicked, this,
                   [this] { BeginNew(false); });
  QObject::connect(add_folder, &QAbstractButton::clicked, this,
                   [this] { BeginNew(true); });
  QObject::connect(save_button_, &QAbstractButton::clicked, this, [this] { Save(); });
  QObject::connect(delete_button_, &QAbstractButton::clicked, this,
                   [this] { Delete(); });
  QObject::connect(browse_button_, &QAbstractButton::clicked, this,
                   [this] { BrowseIcon(); });
  QObject::connect(custom_icon_button_, &QAbstractButton::clicked, this,
                   [this] { EditTextIcon(); });
  QObject::connect(default_icon_button_, &QAbstractButton::clicked, this, [this] {
    icon_text_.clear();
    loading_ = true;
    icon_edit_->setText(QString());
    loading_ = false;
    UpdatePreview();
  });
  QObject::connect(title_edit_, &QLineEdit::textEdited, this,
                   [this] { UpdatePreview(); });
  QObject::connect(icon_edit_, &QLineEdit::textEdited, this, [this] {
    // 旧版：手改图标地址就放弃文字图标。
    icon_text_.clear();
    UpdatePreview();
  });
  QObject::connect(tree_, &QTreeWidget::currentItemChanged, this,
                   [this](QTreeWidgetItem* current, QTreeWidgetItem*) {
                     if (loading_ || current == nullptr) {
                       return;
                     }
                     Select(current->data(0, Qt::UserRole).toString().toStdString());
                   });
  QObject::connect(tree_, &QWidget::customContextMenuRequested, this,
                   [this](const QPoint& position) { ShowRowMenu(position); });

  SetEditorEnabled(false);
}

void BookmarkManagerWindow::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  // 不画标题栏分隔线：整扇窗口是一块表面，标题栏和内容之间不要硬边。
  ui::PaintWindowBackdrop(painter, rect());
  // ElaDialog 的纯色底会盖住渐变，所以只走 QDialog 的默认绘制。
  QDialog::paintEvent(event);
}

void BookmarkManagerWindow::Reload() {
  if (tree_ == nullptr || store_ == nullptr) {
    return;
  }
  loading_ = true;
  tree_->clear();

  std::function<void(QTreeWidgetItem*, const std::optional<std::string>&)> fill =
      [&](QTreeWidgetItem* parent, const std::optional<std::string>& parent_id) {
        std::vector<const Bookmark*> children = store_->ChildrenOf(parent_id);
        for (const Bookmark& draft : drafts_) {
          if (draft.parent_id == parent_id) {
            children.push_back(&draft);
          }
        }
        for (const Bookmark* bookmark : children) {
          auto* item = parent == nullptr ? new QTreeWidgetItem(tree_)
                                         : new QTreeWidgetItem(parent);
          item->setText(0, QString::fromStdString(bookmark->title));
          item->setIcon(0, IconFor(*bookmark));
          item->setData(0, Qt::UserRole, QString::fromStdString(bookmark->id));
          item->setSizeHint(0, QSize(0, 28));
          item->setFlags(item->flags() | Qt::ItemIsDragEnabled |
                         Qt::ItemIsDropEnabled);
          if (bookmark->is_folder) {
            fill(item, std::optional<std::string>(bookmark->id));
          }
        }
      };
  fill(nullptr, std::nullopt);
  tree_->expandAll();

  RebuildFolderCombo();

  if (!selected_id_.empty()) {
    if (QTreeWidgetItem* item = FindItem(selected_id_)) {
      tree_->setCurrentItem(item);
    } else {
      selected_id_.clear();
      SetEditorEnabled(false);
    }
  } else {
    SetEditorEnabled(false);
  }
  loading_ = false;
  if (RowLogEnabled()) {
    // 行位置要等这一轮事件循环把布局落定才量得准：Reload 里直接量，子控件还
    // 停在 (0,0)，探针照着日志投消息就全投到标题栏上。
    QTimer::singleShot(0, this, [this] { LogRowGeometry(tree_, this); });
  }
}

void BookmarkManagerWindow::RebuildFolderCombo() {
  if (folder_combo_ == nullptr || store_ == nullptr) {
    return;
  }
  const bool previous = loading_;
  loading_ = true;
  folder_combo_->clear();
  folder_combo_->addItem(QString::fromUtf8("顶层"), QString());
  for (const BookmarkStore::Row& row : store_->FlattenFolders()) {
    if (row.bookmark == nullptr) {
      continue;
    }
    // 用全角空格做缩进，和旧版 new string('　', depth) 一致。
    const QString indent(static_cast<int>(row.depth), QChar(0x3000));
    folder_combo_->addItem(indent + QString::fromStdString(row.bookmark->title),
                           QString::fromStdString(row.bookmark->id));
  }
  loading_ = previous;
}

void BookmarkManagerWindow::RefreshRowIcons() {
  if (tree_ == nullptr) {
    return;
  }
  std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* parent) {
    const int count = parent == nullptr ? tree_->topLevelItemCount()
                                        : parent->childCount();
    for (int index = 0; index < count; ++index) {
      QTreeWidgetItem* item =
          parent == nullptr ? tree_->topLevelItem(index) : parent->child(index);
      if (item == nullptr) {
        continue;
      }
      const std::string id = item->data(0, Qt::UserRole).toString().toStdString();
      const Bookmark* bookmark = store_ != nullptr ? store_->Find(id) : nullptr;
      if (bookmark == nullptr) {
        bookmark = DraftById(id);
      }
      if (bookmark != nullptr) {
        item->setIcon(0, IconFor(*bookmark));
      }
      walk(item);
    }
  };
  walk(nullptr);
  UpdatePreview();
}

void BookmarkManagerWindow::Select(const std::string& id) {
  if (loading_) {
    return;
  }
  if (RowLogEnabled()) {
    LogApp("[bm] 选中=" + (id.empty() ? std::string("<空>") : id));
  }
  CaptureDraft();
  selected_id_ = id;
  FillEditor();
}

void BookmarkManagerWindow::FillEditor() {
  const Bookmark* bookmark = Current();
  if (bookmark == nullptr) {
    SetEditorEnabled(false);
    return;
  }

  loading_ = true;
  title_edit_->setText(QString::fromStdString(bookmark->title));
  url_edit_->setText(QString::fromStdString(bookmark->url));
  icon_edit_->setText(QString::fromStdString(bookmark->icon_source));
  icon_text_ = QString::fromStdString(bookmark->icon_text);
  // 空值和 #88AEE0 都表示「跟随强调色」（旧版建书签时把当时的强调色烤进了
  // IconColor，默认值恰好也是 #88AEE0）。这里统一归成空，色板的高亮才会落在
  // 「跟随强调色」那一格，下次保存也把这一档写清。
  const QString stored_color =
      QString::fromStdString(bookmark->icon_color).trimmed();
  icon_color_ = stored_color.compare(QLatin1String(kDefaultAccentColor),
                                     Qt::CaseInsensitive) == 0
                    ? QString()
                    : stored_color;
  sidebar_check_->setChecked(bookmark->show_in_sidebar);
  const QString parent_id =
      bookmark->parent_id ? QString::fromStdString(*bookmark->parent_id) : QString();
  int folder_index = 0;
  for (int index = 0; index < folder_combo_->count(); ++index) {
    if (folder_combo_->itemData(index).toString() == parent_id) {
      folder_index = index;
      break;
    }
  }
  folder_combo_->setCurrentIndex(folder_index);
  loading_ = false;

  url_edit_->setVisible(!bookmark->is_folder);
  url_label_->setVisible(!bookmark->is_folder);
  SetEditorEnabled(true);
  hint_->clear();
  UpdatePreview();
}

void BookmarkManagerWindow::SelectBookmark(const std::string& id) {
  if (id.empty()) {
    return;
  }
  if (FindItem(id) == nullptr) {
    Reload();
  }
  if (QTreeWidgetItem* item = FindItem(id)) {
    loading_ = true;
    tree_->setCurrentItem(item);
    loading_ = false;
    Select(id);
  }
}

void BookmarkManagerWindow::CaptureDraft() {
  if (loading_) {
    return;
  }
  Bookmark* draft = DraftById(selected_id_);
  if (draft == nullptr) {
    return;
  }
  draft->title = title_edit_->text().toStdString();
  draft->url = url_edit_->text().toStdString();
  draft->icon_source = icon_edit_->text().toStdString();
  draft->icon_text = NormalizeIconText(icon_text_.toStdString());
  draft->icon_color = icon_color_.toStdString();
  draft->show_in_sidebar = sidebar_check_->isChecked();
  const QString parent_id = folder_combo_->currentData().toString();
  draft->parent_id = parent_id.isEmpty()
                         ? std::nullopt
                         : std::optional<std::string>(parent_id.toStdString());
  if (QTreeWidgetItem* item = FindItem(selected_id_)) {
    item->setText(0, QString::fromStdString(draft->title));
  }
}

void BookmarkManagerWindow::SetEditorEnabled(bool enabled) {
  for (QWidget* widget :
       {static_cast<QWidget*>(title_edit_), static_cast<QWidget*>(url_edit_),
        static_cast<QWidget*>(icon_edit_), static_cast<QWidget*>(folder_combo_),
        static_cast<QWidget*>(sidebar_check_), static_cast<QWidget*>(save_button_),
        static_cast<QWidget*>(delete_button_), static_cast<QWidget*>(browse_button_),
        static_cast<QWidget*>(custom_icon_button_),
        static_cast<QWidget*>(default_icon_button_)}) {
    if (widget != nullptr) {
      widget->setEnabled(enabled);
    }
  }
  if (enabled) {
    return;
  }
  // 保存/恢复，不要直接置 false：Reload 里本来就处于 loading_ 状态，
  // 提前置 false 会让后面的 setCurrentItem 触发一次 Select 递归。
  const bool previous = loading_;
  loading_ = true;
  if (title_edit_ != nullptr) {
    title_edit_->clear();
    url_edit_->clear();
    icon_edit_->clear();
    sidebar_check_->setChecked(false);
    folder_combo_->setCurrentIndex(0);
  }
  loading_ = previous;
  icon_text_.clear();
  if (preview_ != nullptr) {
    preview_->clear();
    preview_->setStyleSheet(PreviewPlaceholderStyle());
    preview_->setToolTip(QString::fromUtf8("图标预览"));
  }
}

void BookmarkManagerWindow::UpdatePreview() {
  if (preview_ == nullptr) {
    return;
  }
  const Bookmark* current = Current();
  if (current == nullptr) {
    preview_->clear();
    preview_->setStyleSheet(PreviewPlaceholderStyle());
    preview_->setToolTip(QString::fromUtf8("图标预览"));
    return;
  }
  Bookmark draft = *current;
  draft.title = title_edit_->text().toStdString();
  draft.icon_text = NormalizeIconText(icon_text_.toStdString());
  draft.icon_source = icon_edit_->text().trimmed().toStdString();
  draft.icon_color = icon_color_.toStdString();
  preview_->setPixmap(RenderIcon(icons_, draft, 32, IsDark(), devicePixelRatioF()));
  preview_->setStyleSheet(QString());
  preview_->setToolTip(icon_text_.isEmpty()
                           ? QString::fromUtf8("图标预览")
                           : QString::fromUtf8("文字图标：") + icon_text_);
}

void BookmarkManagerWindow::BeginNew(bool folder) {
  CreateBookmark(folder, folder ? "新文件夹" : "新书签", "");
}

void BookmarkManagerWindow::BeginNewBookmark(const std::string& title,
                                             const std::string& url) {
  CreateBookmark(false, title, url);
}

void BookmarkManagerWindow::CreateBookmark(bool folder, const std::string& title,
                                            const std::string& url) {
  BookmarkCreationOptions options;
  options.folder = folder;
  options.manager = true;
  if (const Bookmark* current = Current()) {
    options.parent_id = current->is_folder ? current->id : current->parent_id.value_or("");
  }
  std::string created;
  if (!ShowAddBookmarkDialog(this, store_, title, url, &created, options)) return;
  Reload();
  SelectBookmark(created);
  if (on_changed_) on_changed_();
}

void BookmarkManagerWindow::BeginDraft(bool folder) {
  if (store_ == nullptr) {
    return;
  }
  CaptureDraft();
  Bookmark draft;
  draft.id = "draft:" + std::to_string(next_draft_++);
  draft.is_folder = folder;
  draft.title = folder ? std::string("新文件夹") : std::string("新书签");
  draft.show_in_sidebar = true;
  // icon_color 留空 = 跟随强调色，不再烤一份创建时的颜色。
  drafts_.push_back(draft);
  selected_id_ = draft.id;
  Reload();
  // 不能走 Select()：它会先 CaptureDraft，把编辑区里上一个书签的内容写进
  // 这个刚建好的草稿，默认标题「新书签」就被覆盖了。
  FillEditor();
  if (title_edit_ != nullptr) {
    title_edit_->setFocus();
    title_edit_->selectAll();
  }
}

void BookmarkManagerWindow::BeginDraftBookmark(const std::string& title,
                                             const std::string& url) {
  if (store_ == nullptr) {
    return;
  }
  CaptureDraft();
  Bookmark draft;
  draft.id = "draft:" + std::to_string(next_draft_++);
  draft.title = title;
  draft.url = url;
  draft.show_in_sidebar = true;
  drafts_.push_back(draft);
  selected_id_ = draft.id;
  Reload();
  // 不能走 Select()：它会先 CaptureDraft，把编辑区里上一个书签的内容写进
  // 这个刚建好的草稿，默认标题「新书签」就被覆盖了。
  FillEditor();
  if (title_edit_ != nullptr) {
    title_edit_->setFocus();
    title_edit_->selectAll();
  }
}

void BookmarkManagerWindow::Save() {
  const Bookmark* current = Current();
  if (current == nullptr || store_ == nullptr) {
    return;
  }
  const QString title = title_edit_->text().trimmed();
  if (title.isEmpty()) {
    hint_->setText(QString::fromUtf8("名称不能为空。"));
    return;
  }
  Bookmark edited = *current;
  edited.title = title.toStdString();
  if (!edited.is_folder) {
    const QString url_text = url_edit_->text().trimmed();
    const QUrl parsed(url_text);
    if (!parsed.isValid() ||
        (parsed.scheme() != QLatin1String("http") &&
         parsed.scheme() != QLatin1String("https"))) {
      hint_->setText(QString::fromUtf8("请输入有效的 HTTP 或 HTTPS 网址。"));
      return;
    }
    edited.url = url_text.toStdString();
  } else {
    edited.url.clear();
  }
  const QString icon_text = icon_edit_->text().trimmed();
  if (!icon_text.isEmpty()) {
    const QUrl icon_url(icon_text);
    const bool valid_file = QFileInfo::exists(icon_text);
    const bool valid_url =
        icon_url.isValid() &&
        (icon_url.scheme() == QLatin1String("http") ||
         icon_url.scheme() == QLatin1String("https") ||
         icon_url.scheme() == QLatin1String("file"));
    if (!valid_file && !valid_url) {
      hint_->setText(QString::fromUtf8("图标应为网址或存在的本地文件。"));
      return;
    }
    edited.icon_source =
        valid_file
            ? QUrl::fromLocalFile(QFileInfo(icon_text).absoluteFilePath())
                  .toString()
                  .toStdString()
            : icon_text.toStdString();
  } else {
    edited.icon_source.clear();
  }
  edited.icon_text = NormalizeIconText(icon_text_.toStdString());
  edited.icon_color = icon_color_.toStdString();
  edited.show_in_sidebar = sidebar_check_->isChecked();
  const QString parent_id = folder_combo_->currentData().toString();
  edited.parent_id = parent_id.isEmpty()
                         ? std::nullopt
                         : std::optional<std::string>(parent_id.toStdString());

  std::string error;
  const bool is_draft = DraftById(selected_id_) != nullptr;
  if (is_draft) {
    const std::string new_id = store_->Add(edited, &error);
    if (new_id.empty()) {
      hint_->setText(QString::fromStdString(error));
      return;
    }
    drafts_.erase(std::remove_if(drafts_.begin(), drafts_.end(),
                                 [this](const Bookmark& draft) {
                                   return draft.id == selected_id_;
                                 }),
                  drafts_.end());
    selected_id_ = new_id;
  } else if (!store_->Update(selected_id_, edited, &error)) {
    hint_->setText(QString::fromStdString(error));
    return;
  }

  hint_->clear();
  Reload();
  Select(selected_id_);
  if (on_changed_) {
    on_changed_();
  }
}

void BookmarkManagerWindow::Delete() {
  const Bookmark* current = Current();
  if (current == nullptr) {
    return;
  }
  const bool is_draft = DraftById(selected_id_) != nullptr;
  const QString title = QString::fromStdString(current->title);
  const QString question =
      current->is_folder
          ? QString::fromUtf8("删除文件夹时，其下的书签也会一起删除。\n\n确定删除「%1」？")
                .arg(title)
          : QString::fromUtf8("确定删除「%1」？").arg(title);

  ShellDialog box(this);
  box.setIsStayTop(false);
  box.setWindowTitle(QString::fromUtf8(current->is_folder ? "删除文件夹" : "删除书签"));
  box.setIsFixedSize(true);
  box.resize(340, current->is_folder ? 190 : 150);
  auto* layout = new QVBoxLayout(&box);
  layout->setContentsMargins(18, 12, 18, 14);
  auto* message = new ElaText(question, kLabelPixelSize, &box);
  message->setWordWrap(true);
  layout->addWidget(message);
  layout->addStretch();
  auto* actions = new QHBoxLayout;
  auto* remove = new ElaPushButton(QString::fromUtf8("删除"), &box);
  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), &box);
  for (auto* button : {remove, cancel}) button->setFixedSize(88, 30);
  cancel->setDefault(true);
  actions->addStretch();
  // 与全应用其它对话框一致：取消在左，主按钮在右。
  actions->addWidget(cancel);
  actions->addWidget(remove);
  layout->addLayout(actions);
  QObject::connect(remove, &QAbstractButton::clicked, &box, &QDialog::accept);
  QObject::connect(cancel, &QAbstractButton::clicked, &box, &QDialog::reject);
  cancel->setFocus();
  box.move(frameGeometry().center() - QPoint(box.width()/2, box.height()/2));
  if (box.exec() != QDialog::Accepted) return;

  if (is_draft) {
    drafts_.erase(std::remove_if(drafts_.begin(), drafts_.end(),
                                 [this](const Bookmark& draft) {
                                   return draft.id == selected_id_;
                                 }),
                  drafts_.end());
  } else if (store_ != nullptr) {
    const size_t removed = store_->Remove(selected_id_);
    LogApp("书签管理器删除: " + title.toStdString() + " 共 " +
           std::to_string(removed) + " 条");
  }
  selected_id_.clear();
  Reload();
  SetEditorEnabled(false);
  if (on_changed_) {
    on_changed_();
  }
}

void BookmarkManagerWindow::HandleDrop(const std::string& source_id,
                                       const std::string& target_id,
                                       int kind) {
  std::string source = source_id;
  std::string target = target_id;
  if (store_ == nullptr || source.empty()) {
    return;
  }
  if (source == target) return;
  CaptureDraft();
  // 返回值空 = 真的搬动了，非空 = 这一拖为什么没动。每个落点都要留下一行
  // [bm] 日志：「拖放没生效」和「本来就不用动」在界面上长得一模一样，没有
  // 这一行探针就分不清是哪一种。
  std::string error;
  bool folder_created = false;
  const auto persist_folder = [&](std::string& id) {
    const Bookmark* draft = DraftById(id);
    if (draft == nullptr) return true;
    if (!draft->is_folder) {
      error = "请先填写并保存新书签的网址。";
      return false;
    }
    Bookmark folder = *draft;
    folder.title = QString::fromStdString(folder.title).trimmed().toStdString();
    if (folder.title.empty()) {
      error = "文件夹名称不能为空。";
      return false;
    }
    const std::string old_id = id;
    id = store_->Add(folder, &error);
    if (id.empty()) { id = old_id; return false; }
    drafts_.erase(std::remove_if(drafts_.begin(), drafts_.end(),
        [&](const Bookmark& item) { return item.id == old_id; }), drafts_.end());
    if (selected_id_ == old_id) selected_id_ = id;
    folder_created = true;
    return true;
  };
  const auto move = [&]() -> std::string {
    if (!persist_folder(source)) return error;
    if (!target.empty() && !persist_folder(target)) return error;
    if (target.empty()) {
      const std::vector<const Bookmark*> roots = store_->ChildrenOf(std::nullopt);
      if (roots.empty()) {
        return "还没有顶层书签";
      }
      if (roots.back()->id == source) {
        return "已经在顶层末尾";
      }
      if (!store_->Move(source, roots.back()->id, DropPosition::kAfter, &error)) {
        return error.empty() ? "静默忽略" : error;
      }
      return std::string();
    }
    DropPosition position = DropPosition::kAfter;
    if (kind == 0) {
      position = DropPosition::kBefore;
    } else if (kind == 2) {
      const Bookmark* folder = store_->Find(target);
      position = (folder != nullptr && folder->is_folder) ? DropPosition::kInside
                                                          : DropPosition::kAfter;
    }
    if (!store_->Move(source, target, position, &error)) {
      // 拖到自己或自己的后代身上是故意不动的（见 BookmarkStore::Move）。
      return error.empty() ? "拖回自己或自己的后代" : error;
    }
    return std::string();
  };
  const std::string skipped = move();
  const std::string moved_text =
      skipped.empty() ? std::string("是") : "否（" + skipped + "）";
  const std::string target_text =
      target.empty() ? std::string("顶层末尾") : target;
  LogApp("[bm] 拖放：源=" + source + " 目标=" + target_text + " 落点=" +
         std::to_string(kind) + " 移动=" + moved_text);
  if (!skipped.empty()) {
    if (folder_created) {
      Reload();
      Select(source);
      if (on_changed_) on_changed_();
    }
    hint_->setText(QString::fromStdString(skipped));
    return;
  }
  Reload();
  Select(source);
  if (on_changed_) {
    on_changed_();
  }
}

void BookmarkManagerWindow::ShowRowMenu(const QPoint& position) {
  if (tree_ == nullptr || store_ == nullptr) {
    return;
  }
  QTreeWidgetItem* item = tree_->itemAt(position);
  if (item == nullptr) {
    return;
  }
  const std::string id = item->data(0, Qt::UserRole).toString().toStdString();
  if (DraftById(id) != nullptr) {
    return;
  }
  const Bookmark* bookmark = store_->Find(id);
  if (bookmark == nullptr) {
    return;
  }
  const std::vector<const Bookmark*> siblings =
      store_->ChildrenOf(bookmark->parent_id);
  int index = -1;
  for (size_t i = 0; i < siblings.size(); ++i) {
    if (siblings[i]->id == id) {
      index = static_cast<int>(i);
    }
  }
  std::string previous_id;
  std::string next_id;
  if (index > 0) {
    previous_id = siblings[static_cast<size_t>(index) - 1]->id;
  }
  if (index >= 0 && static_cast<size_t>(index) + 1 < siblings.size()) {
    next_id = siblings[static_cast<size_t>(index) + 1]->id;
  }

  QMenu menu(tree_);
  ui::PolishPopupMenu(&menu);
  AddBookmarkOpenActions(&menu, store_, id);
  if (!bookmark->is_folder) menu.addSeparator();
  QAction* up = menu.addAction(QString::fromUtf8("上移"));
  QAction* down = menu.addAction(QString::fromUtf8("下移"));
  up->setEnabled(!previous_id.empty());
  down->setEnabled(!next_id.empty());
  QAction* chosen = menu.exec(tree_->viewport()->mapToGlobal(position));
  if (chosen == nullptr) {
    return;
  }
  std::string error;
  if (chosen == up) {
    store_->Move(id, previous_id, DropPosition::kBefore, &error);
  } else if (chosen == down) {
    store_->Move(id, next_id, DropPosition::kAfter, &error);
  } else {
    return;
  }
  if (!error.empty()) {
    hint_->setText(QString::fromStdString(error));
    return;
  }
  Reload();
  Select(id);
  if (on_changed_) {
    on_changed_();
  }
}

void BookmarkManagerWindow::BrowseIcon() {
  const QString path = QFileDialog::getOpenFileName(
      this, QString::fromUtf8("选择图标文件"), QString(),
      QString::fromUtf8("图片 (*.png *.jpg *.jpeg *.ico *.webp)"));
  if (path.isEmpty()) {
    return;
  }
  const QString directory =
      QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
          .filePath(QString::fromUtf8("Grancypher/BookmarkIcons"));
  if (!QDir().mkpath(directory)) {
    hint_->setText(QString::fromUtf8("无法创建图标目录。"));
    return;
  }
  const QString extension = QFileInfo(path).suffix();
  const QString destination =
      QDir(directory).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) +
                               (extension.isEmpty() ? QString()
                                                    : "." + extension));
  if (!QFile::copy(path, destination)) {
    hint_->setText(QString::fromUtf8("复制图标失败。"));
    return;
  }
  loading_ = true;
  icon_edit_->setText(QUrl::fromLocalFile(destination).toString());
  icon_text_.clear();
  loading_ = false;
  UpdatePreview();
}

void BookmarkManagerWindow::EditTextIcon() {
  if (Current() == nullptr) {
    return;
  }
  ShellDialog dialog(this);
  dialog.setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  dialog.setIsStayTop(false);
  dialog.setWindowTitle(QString::fromUtf8("自定义文字图标"));
  dialog.setIsFixedSize(true);
  dialog.setAppBarHeight(30);
  dialog.resize(400, 310);

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(16, 10, 16, 12);
  root->setSpacing(8);

  root->addWidget(
      new ElaText(QString::fromUtf8("显示文字（最多 4 个字）"), kLabelPixelSize, &dialog));
  auto* text_edit = new ElaLineEdit(&dialog);
  text_edit->setText(icon_text_);
  text_edit->setPlaceholderText(
      QString::fromUtf8("例如：碧、共斗、素材库、每日任务"));
  root->addWidget(text_edit);

  auto* tip = new ElaText(
      QString::fromUtf8("按字数自动排版：单字居中、双字并排、三字上一下二、"
                        "四字两行两列。"),
      kHintPixelSize, &dialog);
  tip->setTextStyle(ElaTextType::Caption);
  tip->setWordWrap(true);
  root->addWidget(tip);

  auto* previews = new QWidget(&dialog);
  auto* preview_row = new QHBoxLayout(previews);
  preview_row->setContentsMargins(0, 0, 0, 0);
  preview_row->setSpacing(18);
  auto* large = new QLabel(previews);
  large->setFixedSize(84, 84);
  auto* medium = new QLabel(previews);
  medium->setFixedSize(24, 24);
  auto* small = new QLabel(previews);
  small->setFixedSize(16, 16);
  preview_row->addWidget(large);
  preview_row->addWidget(medium);
  preview_row->addWidget(small);
  preview_row->addStretch(1);
  root->addWidget(previews);
  previews->setFixedHeight(84);

  auto* error = new ElaText(QString(), kHintPixelSize, &dialog);
  error->setWordWrap(true);
  error->setStyleSheet(
      QStringLiteral("color:%1;")
          .arg(ui::Role(ElaThemeType::StatusDanger).name(QColor::HexArgb)));
  root->addWidget(error);

  root->addWidget(new ElaText(QString::fromUtf8("图标颜色"), kLabelPixelSize, &dialog));
  auto* swatch_row = new QWidget(&dialog);
  auto* swatch_layout = new QHBoxLayout(swatch_row);
  swatch_layout->setContentsMargins(0, 0, 0, 0);
  swatch_layout->setSpacing(8);
  root->addWidget(swatch_row);

  // 色板的初值就是书签存的图标色；空表示「跟随强调色」。以前图标文字为空时
  // 会拿当前强调色当起点，等于每编辑一次就多烤一份颜色快照。
  QString color = icon_color_;

  std::vector<AccentSwatch*> swatches;
  const auto append_swatch = [&](const char* name, const QString& hex) {
    auto* swatch = new AccentSwatch(hex.isEmpty() ? ui::Role(ElaThemeType::PrimaryNormal) : QColor(hex), swatch_row);
    swatch->setToolTip(QString::fromUtf8(name));
    swatch->setProperty("hex", hex);
    swatch_layout->addWidget(swatch);
    swatches.push_back(swatch);
  };
  append_swatch("跟随强调色", QString());
  for (const AccentPreset& preset : kAccentPresets) {
    append_swatch(preset.name, QString::fromLatin1(preset.hex));
  }
  auto* custom_color = new AccentSwatch(QColor(), swatch_row, true);
  custom_color->setToolTip(QString::fromUtf8("自选颜色…"));
  custom_color->setAccessibleName(QString::fromUtf8("自选颜色"));
  swatch_layout->addWidget(custom_color);
  swatch_layout->addStretch(1);

  auto* actions = new QWidget(&dialog);
  auto* actions_row = new QHBoxLayout(actions);
  actions_row->setContentsMargins(0, 0, 0, 0);
  actions_row->setSpacing(8);
  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), actions);
  auto* accept = new ElaPushButton(QString::fromUtf8("使用此图标"), actions);
  cancel->setMinimumWidth(100);
  accept->setMinimumWidth(120);
  actions_row->addStretch(1);
  actions_row->addWidget(cancel);
  actions_row->addWidget(accept);
  root->addWidget(actions);

  std::function<void()> refresh = [&] {
    const QString value = text_edit->text().trimmed();
    const int count = static_cast<int>(value.toUcs4().size());
    accept->setEnabled(count >= 1 && count <= 4);
    error->setText(count > 4 ? QString::fromUtf8("图标文字最多输入 4 个字。")
                             : QString());
    Bookmark draft;
    draft.title = "?";
    draft.icon_text = NormalizeIconText(value.toStdString());
    draft.icon_color = color.toStdString();
    large->setPixmap(RenderIcon(icons_, draft, 84, IsDark(), devicePixelRatioF()));
    medium->setPixmap(RenderIcon(icons_, draft, 24, IsDark(), devicePixelRatioF()));
    small->setPixmap(RenderIcon(icons_, draft, 16, IsDark(), devicePixelRatioF()));
    bool preset_selected = false;
    for (AccentSwatch* swatch : swatches) {
      const bool active = swatch->property("hex").toString().compare(color, Qt::CaseInsensitive) == 0;
      swatch->setSelected(active);
      preset_selected = preset_selected || active;
    }
    custom_color->setSelected(!preset_selected);
  };

  for (AccentSwatch* swatch : swatches) {
    QObject::connect(swatch, &QAbstractButton::clicked, &dialog, [&, swatch] {
      color = swatch->property("hex").toString();
      refresh();
    });
  }
  QObject::connect(custom_color, &QAbstractButton::clicked, &dialog, [&] {
    // 「跟随强调色」是空值，颜色对话框没有合法初值会退回系统默认，这里用当前
    // 强调色当起点。
    const QColor seed =
        color.isEmpty() ? ui::Role(ElaThemeType::PrimaryNormal) : QColor(color);
    const QColor picked = ShowAccentColorDialog(seed, &dialog);
    if (picked.isValid()) {
      color = picked.name(QColor::HexRgb);
      refresh();
    }
  });
  QObject::connect(text_edit, &QLineEdit::textChanged, &dialog,
                   [&] { refresh(); });
  QObject::connect(cancel, &QAbstractButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(accept, &QAbstractButton::clicked, &dialog, &QDialog::accept);

  refresh();
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  loading_ = true;
  icon_edit_->setText(QString());
  icon_text_ =
      QString::fromStdString(NormalizeIconText(text_edit->text().trimmed().toStdString()));
  icon_color_ = color;
  loading_ = false;
  UpdatePreview();
}

void BookmarkManagerWindow::OpenTextIconEditor() { EditTextIcon(); }

// ---------------------------------------------------------------------------
// 自检
// ---------------------------------------------------------------------------
//
// 为什么需要它：沙箱里 SetCursorPos / mouse_event 被静默拦截，投递给**非激活**
// 顶层窗口的合成鼠标消息 Qt 也不处理（PostMessage 返回成功但界面毫无反应）。
// 所以「点树 → 编辑区填充」「拖动排序」这些只能从应用内部驱动一遍，把状态写进
// 日志核对。正式运行不会走到这里。
void BookmarkManagerWindow::RunSelfTest() {
  if (tree_ == nullptr) {
    LogApp("[bm] 自检：树还没建好");
    return;
  }
  LogApp("[bm] 自检开始 顶层项=" + std::to_string(tree_->topLevelItemCount()));

  const auto describe = [&](const char* stage) {
    LogApp(std::string("[bm] ") + stage + " 选中=" +
           (selected_id_.empty() ? std::string("<空>") : selected_id_) +
           " 名称框=" + title_edit_->text().toStdString() + " 网址框=" +
           url_edit_->text().toStdString() + " 网址可见=" +
           (url_edit_->isVisible() ? "1" : "0") + " 编辑区可用=" +
           (save_button_->isEnabled() ? "1" : "0") + " 预览有图=" +
           (preview_->pixmap().isNull() ? "0" : "1") + " 文件夹下拉=" +
           std::to_string(folder_combo_->count()) + " 草稿=" +
           std::to_string(drafts_.size()));
  };

  if (tree_->topLevelItemCount() == 0) {
    LogApp("[bm] 自检：没有任何书签，跳过");
    return;
  }

  // 1) 选中第一条：等价于点一下树。
  //    注意只存 id——后面 BeginNew 会 Reload 重建整棵树，QTreeWidgetItem*
  //    在那之后就全是野指针了。
  const std::string first_id =
      tree_->topLevelItem(0)->data(0, Qt::UserRole).toString().toStdString();
  tree_->setCurrentItem(tree_->topLevelItem(0));
  describe("选中首条");

  // 2) 找第一个文件夹：文件夹不该显示「网址」。
  std::function<QTreeWidgetItem*(QTreeWidgetItem*)> find_folder =
      [&](QTreeWidgetItem* parent) -> QTreeWidgetItem* {
    const int count =
        parent == nullptr ? tree_->topLevelItemCount() : parent->childCount();
    for (int index = 0; index < count; ++index) {
      QTreeWidgetItem* item =
          parent == nullptr ? tree_->topLevelItem(index) : parent->child(index);
      const std::string id = item->data(0, Qt::UserRole).toString().toStdString();
      const Bookmark* bookmark = store_ != nullptr ? store_->Find(id) : nullptr;
      if (bookmark != nullptr && bookmark->is_folder) {
        return item;
      }
      if (QTreeWidgetItem* found = find_folder(item)) {
        return found;
      }
    }
    return nullptr;
  };
  if (QTreeWidgetItem* folder = find_folder(nullptr)) {
    tree_->setCurrentItem(folder);
    describe("选中文件夹");
  } else {
    LogApp("[bm] 自检：没有文件夹项");
  }

  // 3) 新建书签 / 新建文件夹 → 草稿，不落数据。
  BeginDraft(false);
  describe("新建书签草稿");
  BeginDraft(true);
  describe("新建文件夹草稿");

  // 4) 回到首条，草稿内容应被 CaptureDraft 保存下来。
  if (QTreeWidgetItem* item = FindItem(first_id)) {
    tree_->setCurrentItem(item);
  }
  describe("回到首条");

  // 5) 拖动排序：把最后一条**真实**顶层项拖到第一条之前，再拖回去。
  //    草稿不参与排序（HandleDrop 会直接挡掉），所以源必须跳过 draft:。
  std::string last_id;
  int real_top_count = 0;
  for (int index = 0; index < tree_->topLevelItemCount(); ++index) {
    const std::string id = tree_->topLevelItem(index)
                               ->data(0, Qt::UserRole)
                               .toString()
                               .toStdString();
    if (DraftById(id) == nullptr) {
      last_id = id;  // 循环递增，最后留下的就是最后一条真实项
      ++real_top_count;
    }
  }
  if (!last_id.empty() && last_id != first_id && real_top_count >= 2) {
    const auto order = [&] {
      std::string out;
      const int count = tree_->topLevelItemCount();
      for (int index = 0; index < count; ++index) {
        if (!out.empty()) {
          out += ",";
        }
        out += tree_->topLevelItem(index)->text(0).toStdString();
      }
      return out;
    };
    LogApp("[bm] 排序前：" + order());
    HandleDrop(last_id, first_id, 0);
    LogApp("[bm] 拖到最前之后：" + order());
    // 放回顶层末尾（target 为空 = 顶层末尾），这样数据能还原成原样。
    HandleDrop(last_id, std::string(), 1);
    LogApp("[bm] 拖回末尾之后：" + order());
  } else {
    LogApp("[bm] 自检：顶层真实项不足 2 条，跳过拖动排序");
  }

  // 6) 保存的落盘往返：建一个临时书签 → Save（走 Add）→ 再从 store 删掉还原。
  //    Delete() 里有模态确认框，自检里会卡住，所以删除只验证 store 层。
  if (store_ != nullptr) {
    const size_t before = store_->bookmarks().size();
    BeginDraftBookmark("自检临时", "https://example.com/selftest");
    Save();
    const std::string created_id = selected_id_;
    const Bookmark* created = store_->Find(created_id);
    LogApp("[bm] 保存草稿：新增=" + std::string(created != nullptr ? "1" : "0") +
           " 标题=" + (created != nullptr ? created->title : std::string("<无>")) +
           " 地址=" + (created != nullptr ? created->url : std::string("<无>")) +
           " 总数=" + std::to_string(store_->bookmarks().size()) + " 草稿=" +
           std::to_string(drafts_.size()) + " 提示=" + hint_->text().toStdString());
    if (created != nullptr) {
      const size_t removed = store_->Remove(created_id);
      selected_id_.clear();
      Reload();
      SetEditorEnabled(false);
      if (on_changed_) {
        on_changed_();
      }
      LogApp("[bm] 删除还原：移除=" + std::to_string(removed) + " 总数=" +
             std::to_string(store_->bookmarks().size()) + " 原始=" +
             std::to_string(before));
    }
  }

  // Regression: a fresh folder accepts a bookmark without pressing Save.
  if (store_ != nullptr) {
    Bookmark probe;
    probe.title = "拖放验证";
    probe.url = "https://example.com/draft-folder-probe";
    std::string error;
    const auto probe_id = store_->Add(probe, &error);
    BeginDraft(true);
    const auto folder_draft = selected_id_;
    title_edit_->setText(QString::fromUtf8("未保存的目标文件夹"));
    HandleDrop(probe_id, folder_draft, 2);
    const auto* moved = store_->Find(probe_id);
    const auto* folder = moved && moved->parent_id ? store_->Find(*moved->parent_id) : nullptr;
    const bool passed = folder && folder->is_folder && folder->title == "未保存的目标文件夹" &&
                        DraftById(folder_draft) == nullptr;
    LogApp(std::string("[bm] 未保存文件夹拖放=") + (passed ? "通过" : "失败"));
    if (folder) store_->Remove(folder->id);
    else store_->Remove(probe_id);
    selected_id_.clear();
    Reload();
    if (on_changed_) on_changed_();
  }

  // 收尾：停在第一条，方便截图看填充状态。
  if (QTreeWidgetItem* item = FindItem(first_id)) {
    tree_->setCurrentItem(item);
  }
  describe("自检结束");
}

}  // namespace grancypher
