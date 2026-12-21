#include "grancypher/host/nav_rail.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include <QtCore/QEvent>
#include <QtCore/QMargins>
#include <QtCore/QTimer>
#include <QtGui/QEnterEvent>
#include <QtGui/QFont>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLayoutItem>
#include <QtWidgets/QVBoxLayout>

#include <ElaFluentIcon.h>
#include <ElaIconButton.h>
#include <ElaTheme.h>

#include "grancypher/host/host_log.h"
#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

// 基准尺寸：竖栏 34 宽时的那一套。`SidebarWidth` 改动时全部按比例缩放，
// 这样 28 和 68 只是同一个设计的放大缩小，不是两套布局。
constexpr int kBaseRailWidth = 34;
constexpr int kBaseButton = 28;
constexpr int kBaseIcon = 16;
constexpr int kBaseSpacing = 2;
constexpr int kBaseMargin = 3;
constexpr int kBaseRadius = 4;
constexpr int kBaseDivider = 6;

// 竖栏宽度的合法范围。旧版 SettingsService 是 28..100，这里保持一致。
constexpr int kMinRailWidth = 28;
constexpr int kMaxRailWidth = 100;

int ScaleBy(int base, int rail_width) {
  const double scale = static_cast<double>(rail_width) / kBaseRailWidth;
  return std::max(1, static_cast<int>(std::lround(base * scale)));
}

// 等价于旧版 `SidebarLayoutPolicy.Normalize` 的前半段：
// 保留 settings 里已有的合法顺序，再把缺的段按「书签是否在工具之上」补上。
std::vector<SidebarSection> NormalizeOrder(const AppSettings& settings) {
  const std::vector<SidebarSection> legacy =
      settings.bookmarks_above_tools
          ? std::vector<SidebarSection>{SidebarSection::kBookmarks,
                                        SidebarSection::kTools,
                                        SidebarSection::kNavigation}
          : std::vector<SidebarSection>{SidebarSection::kTools,
                                        SidebarSection::kBookmarks,
                                        SidebarSection::kNavigation};

  std::vector<SidebarSection> order;
  auto push_unique = [&order](SidebarSection which) {
    for (SidebarSection existing : order) {
      if (existing == which) {
        return;
      }
    }
    order.push_back(which);
  };
  for (SidebarSection which : settings.sidebar_section_order) {
    push_unique(which);
  }
  for (SidebarSection which : legacy) {
    push_unique(which);
  }
  return order;
}

// 等价于旧版 `SidebarLayoutPolicy.Normalize` 的后半段。
//
// 注意 `SidebarSectionRatio` 只是**缺省权重的种子**，不是每次都要用的值：
// 一旦用户拖过分隔条，`SidebarSectionWeights` 里就有数了，再拿 ratio 去覆盖
// 会把用户拖的结果抹掉。所以只有缺失或非法时才回落到 ratio。
std::map<SidebarSection, double> NormalizeWeights(const AppSettings& settings) {
  std::map<SidebarSection, double> weights;
  for (SidebarSection which : {SidebarSection::kBookmarks, SidebarSection::kTools,
                               SidebarSection::kNavigation}) {
    double weight = 0.0;
    const auto found = settings.sidebar_section_weights.find(which);
    if (found != settings.sidebar_section_weights.end() &&
        std::isfinite(found->second) && found->second > 0.0) {
      weight = found->second;
    } else if (which == SidebarSection::kBookmarks) {
      weight = settings.sidebar_section_ratio;
    } else if (which == SidebarSection::kTools) {
      weight = 1.0 - settings.sidebar_section_ratio;
    } else {
      weight = 0.18;
    }
    weights[which] = std::clamp(weight, 0.001, 100.0);
  }

  double total = 0.0;
  for (const auto& pair : weights) {
    total += pair.second;
  }
  if (total > 0.0) {
    for (auto& pair : weights) {
      pair.second /= total;
    }
  }
  return weights;
}

// 按权重分配像素高度，同时保证每段不小于自己的内容高度。
//
// 分两轮就够（只有三段）：第一轮把「按权重算出来的高度装不下内容」的段钉在
// 内容高度上、从剩余空间里扣掉，第二轮把剩下的空间按权重分给其余段。
// 如果扣完还有段装不下（窗口太矮），那一轮自然就变成全部钉住，内容溢出被裁，
// 这也是旧版 Grid 的 MinHeight 行为。
std::vector<int> Distribute(const std::vector<double>& weights,
                            const std::vector<int>& minimums,
                            int available) {
  const size_t count = weights.size();
  std::vector<int> heights(count, 0);
  std::vector<bool> fixed(count, false);
  double remaining = static_cast<double>(available);

  for (size_t pass = 0; pass < count; ++pass) {
    double free_weight = 0.0;
    for (size_t i = 0; i < count; ++i) {
      if (!fixed[i]) {
        free_weight += weights[i];
      }
    }
    if (free_weight <= 0.0) {
      // 权重被手改坏了（全零）：平分剩下的空间，别留一片空白。
      // 变量不能叫 slots —— 那是 Qt 的宏（Q_SLOTS），`int slots = 0;`
      // 会被展开成 `int = 0;`，报 "expected unqualified-id before '=' token"。
      int share = 0;
      for (size_t i = 0; i < count; ++i) {
        if (!fixed[i]) {
          ++share;
        }
      }
      for (size_t i = 0; i < count; ++i) {
        if (!fixed[i]) {
          heights[i] = share > 0 ? static_cast<int>(remaining) / share : 0;
        }
      }
      break;
    }

    bool clamped = false;
    for (size_t i = 0; i < count; ++i) {
      if (fixed[i]) {
        continue;
      }
      const double ideal = remaining * weights[i] / free_weight;
      if (ideal < static_cast<double>(minimums[i])) {
        heights[i] = minimums[i];
        fixed[i] = true;
        remaining -= minimums[i];
        clamped = true;
      }
    }
    if (!clamped) {
      for (size_t i = 0; i < count; ++i) {
        if (fixed[i]) {
          continue;
        }
        heights[i] = static_cast<int>(
            std::lround(remaining * weights[i] / free_weight));
      }
      break;
    }
  }
  return heights;
}

// 日志用：把三段权重拼成一行。
std::string DescribeWeights(const std::map<SidebarSection, double>& weights) {
  std::string text;
  auto append = [&text](const char* name, double value) {
    if (!text.empty()) {
      text += " ";
    }
    text += name;
    text += "=";
    char buffer[32] = {};
    std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    text += buffer;
  };
  const auto bookmarks = weights.find(SidebarSection::kBookmarks);
  const auto tools = weights.find(SidebarSection::kTools);
  const auto navigation = weights.find(SidebarSection::kNavigation);
  if (bookmarks != weights.end()) {
    append("bookmarks", bookmarks->second);
  }
  if (tools != weights.end()) {
    append("tools", tools->second);
  }
  if (navigation != weights.end()) {
    append("navigation", navigation->second);
  }
  return text;
}

// 排查用：GRANCYPHER_LOG_SIDEBAR=1 时把按钮顺序、溢出项打进日志。
bool SidebarLogEnabled() {
  static const bool enabled = [] {
    wchar_t flag[4] = {};
    return ::GetEnvironmentVariableW(L"GRANCYPHER_LOG_SIDEBAR", flag, 4) > 0;
  }();
  return enabled;
}

std::string JoinIds(const std::vector<std::string>& ids) {
  std::string text;
  for (const std::string& id : ids) {
    if (!text.empty()) {
      text += ",";
    }
    text += id;
  }
  return text.empty() ? "(空)" : text;
}

}  // namespace

// 目录顺序就是「第一次运行、settings 里没有 ToolOrder 时」的默认顺序。
// 旧版的默认顺序是账户 / 双窗 / 适配 / 置顶 / 新窗口 / 扩展 / 设置；
// 适配的 id 沿用旧版的 `fit`，导入旧配置时才能对上同一个按钮。
const std::vector<SidebarItemInfo>& SidebarItemCatalog() {
  static const std::vector<SidebarItemInfo> catalog = {
      {kBookmarkMenuIconId, "书签菜单", SidebarSection::kBookmarks,
       ElaIconType::BookBookmark},
      {kAddBookmarkIconId, "收藏当前页面", SidebarSection::kBookmarks,
       ElaIconType::Star},
      {"navigation:back", "后退", SidebarSection::kNavigation,
       ElaIconType::ArrowLeft},
      {"navigation:forward", "前进", SidebarSection::kNavigation,
       ElaIconType::ArrowRight},
      {"navigation:reload", "刷新", SidebarSection::kNavigation,
       ElaIconType::ArrowRotateRight},
      {"navigation:home", "主页", SidebarSection::kNavigation,
       ElaIconType::House},
      // 旧版是「箭头 + 圆点」，Fluent 字体里最接近的是箭头到竖线。
      {"navigation:quick-access", "速达", SidebarSection::kNavigation,
       ElaIconType::ArrowRightToLine},
      {"accounts", "账户配置", SidebarSection::kTools, ElaIconType::AddressCard},
      {"address-bar", "地址栏", SidebarSection::kTools, ElaIconType::Globe},
      {"split", "双视图", SidebarSection::kTools, ElaIconType::Split},
      // 旧版第 4 项「适配」：把窗口宽度贴回游戏画布，手动触发一次测量。
      {"fit", "重新适配游戏画面", SidebarSection::kTools, ElaIconType::Crop},
      {"new-window", "新窗口", SidebarSection::kTools,
       ElaIconType::WindowRestore},
      {"always-on-top", "窗口置顶", SidebarSection::kTools,
       ElaIconType::Thumbtack},
      {"extensions", "扩展管理", SidebarSection::kTools,
       ElaIconType::PuzzlePiece},
      {"settings", "设置", SidebarSection::kTools, ElaIconType::Gear},
  };
  return catalog;
}

// ---------------------------------------------------------------------------
// 段
// ---------------------------------------------------------------------------

// 一段。内容从段顶往下排，剩下的空白由末尾的 stretch 吃掉——旧版 Grid
// 的行也是这个行为（每行内容顶对齐）。
class NavRail::Section : public QWidget {
 public:
  Section(QWidget* parent, SidebarSection which) : QWidget(parent), which_(which) {
    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(0, 0, 0, 0);
    column_->setSpacing(0);
    column_->setAlignment(Qt::AlignTop);
    column_->addStretch(1);
  }

  SidebarSection which() const { return which_; }

  void AddButton(ElaIconButton* button) {
    // 插在 stretch 前面，按钮才会从段顶开始排。
    column_->insertWidget(column_->count() - 1, button, 0, Qt::AlignHCenter);
  }

  // 自定义内容（书签段）占满整段高度；段里不再放图标按钮。
  void SetContent(QWidget* widget) {
    if (content_ == widget) {
      return;
    }
    if (content_ != nullptr) {
      column_->removeWidget(content_);
      content_->deleteLater();
      content_ = nullptr;
    }
    if (widget == nullptr) {
      column_->setAlignment(Qt::AlignTop);
      column_->addStretch(1);
      return;
    }
    // 有内容控件时去掉末尾 stretch，让内容按 stretch=1 填满。
    for (int i = 0; i < column_->count(); ++i) {
      if (column_->itemAt(i)->spacerItem() != nullptr) {
        delete column_->takeAt(i);
        break;
      }
    }
    content_ = widget;
    column_->setAlignment(Qt::Alignment());
    widget->setParent(this);
    column_->insertWidget(0, widget, 1);
  }

  void SetMetrics(int margin, int spacing) {
    column_->setContentsMargins(margin, margin, margin, margin);
    column_->setSpacing(spacing);
  }

  void SetVisualCenter(qreal center) {
    column_->activate();
    // Layouts use integer DIPs. Keep the hit areas in the layout and compensate
    // the last fraction only when painting, for every type of sidebar icon.
    for (int i = 0; i < column_->count(); ++i) {
      QWidget* widget = column_->itemAt(i)->widget();
      if (!widget) continue;
      const qreal offset = center - widget->x() - widget->width() / 2.0;
      if (widget->property("GrancypherIconOffsetX").toDouble() != offset) {
        widget->setProperty("GrancypherIconOffsetX", offset);
        widget->update();
      }
    }
  }

  // 按给定顺序重排这一段里的按钮。只改布局顺序，不销毁控件——
  // 设置页改顺序后按钮还是原来那批，点击信号不用重接。
  void SetButtons(const std::vector<ElaIconButton*>& buttons) {
    // 末尾是 stretch，只摘它前面的控件；自定义内容控件不能动。
    while (column_->count() > 1) {
      if (column_->itemAt(0)->widget() == content_) {
        break;
      }
      delete column_->takeAt(0);
    }
    for (ElaIconButton* button : buttons) {
      if (button != nullptr) {
        column_->insertWidget(column_->count() - 1, button, 0, Qt::AlignHCenter);
      }
    }
  }

  bool HasContent() const {
    if (content_ != nullptr && !content_->isHidden()) {
      return true;
    }
    for (int i = 0; i < column_->count(); ++i) {
      const QWidget* widget = column_->itemAt(i)->widget();
      if (widget != nullptr && widget != content_ && !widget->isHidden()) {
        return true;
      }
    }
    return false;
  }

  // 这一段至少要多高才装得下自己的按钮。拖动分隔条时用它当上下限，
  // 分配高度时用它当最小值——两处必须用同一个数，否则拖完会跳。
  int ContentHeight() const {
    const QMargins margins = column_->contentsMargins();
    int total = margins.top() + margins.bottom();
    int count = 0;
    // 内容控件用最小高度：它自己会把装不下的条目收进菜单，不该把段落
    // 的最小高度顶到「所有书签都展开」那么高。
    if (content_ != nullptr && !content_->isHidden()) {
      total += content_->minimumSizeHint().height();
      ++count;
    }
    for (int i = 0; i < column_->count(); ++i) {
      const QWidget* widget = column_->itemAt(i)->widget();
      if (widget == nullptr || widget == content_ || widget->isHidden()) {
        continue;
      }
      if (count > 0) {
        total += column_->spacing();
      }
      // Icon buttons have a fixed scaled size; their style's sizeHint can be
      // smaller. Underestimating this minimum makes Qt squeeze the gaps while
      // a divider is dragged near the section's lower limit.
      total += widget->sizeHint().expandedTo(widget->minimumSize())
                   .boundedTo(widget->maximumSize()).height();
      ++count;
    }
    return total;
  }

 private:
  SidebarSection which_;
  QVBoxLayout* column_ = nullptr;
  QWidget* content_ = nullptr;
};

// ---------------------------------------------------------------------------
// 分隔条
// ---------------------------------------------------------------------------

// 段之间那条 6px 的拖动带。平时什么都不画（和背景融为一体），鼠标移上去
// 才画一条细线提示「这里能拖」——34 宽的栏里常驻两条线会很脏。
class NavRail::Divider : public QWidget {
 public:
  explicit Divider(NavRail* owner) : QWidget(owner), owner_(owner) {
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::SizeVerCursor);
  }

  void Bind(Section* upper, SidebarSection upper_key, Section* lower,
            SidebarSection lower_key) {
    upper_ = upper;
    upper_key_ = upper_key;
    lower_ = lower;
    lower_key_ = lower_key;
  }

  void SetLocked(bool locked) {
    locked_ = locked;
    setCursor(locked ? Qt::ArrowCursor : Qt::SizeVerCursor);
    if (locked_) {
      hover_ = false;
      update();
    }
  }

  Section* upper() const { return upper_; }
  Section* lower() const { return lower_; }
  SidebarSection upper_key() const { return upper_key_; }
  SidebarSection lower_key() const { return lower_key_; }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.translate(property("GrancypherIconOffsetX").toDouble(), 0);
    painter.setRenderHint(QPainter::Antialiasing);
    const int middle = height() / 2;
    if (!hover_ && !dragging_) {
      // 平时也留一条极淡的分段线：三段之间的关系一眼能看出来，
      // 又不会像常驻分隔条那样把 34px 宽的栏切碎。
      QColor quiet = ElaThemeColor(eTheme->getThemeMode(), BasicBaseLine);
      quiet.setAlpha(ui::Dark() ? 70 : 58);
      painter.setPen(quiet);
      painter.drawLine(9, middle, std::max(9, width() - 10), middle);
      return;
    }
    QColor active = ui::Role(ElaThemeType::BasicBorderHover);
    active.setAlpha(ui::Dark() ? 200 : 160);
    painter.setPen(QPen(active, dragging_ ? 2 : 1));
    painter.drawLine(7, middle, std::max(7, width() - 8), middle);
  }

  void enterEvent(QEnterEvent* event) override {
    QWidget::enterEvent(event);
    if (!locked_) {
      hover_ = true;
      update();
    }
  }

  void leaveEvent(QEvent* event) override {
    QWidget::leaveEvent(event);
    hover_ = false;
    update();
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (SidebarLogEnabled()) {
      LogApp("侧栏分隔条按下 locked=" + std::to_string(locked_ ? 1 : 0) +
             " button=" + std::to_string(static_cast<int>(event->button())) +
             " global_y=" +
             std::to_string(event->globalPosition().toPoint().y()));
    }
    if (locked_ || owner_->drag_button_ || event->button() != Qt::LeftButton) {
      event->ignore();
      return;
    }
    dragging_ = true;
    hover_ = true;
    update();
    owner_->BeginDrag(this, event->globalPosition().toPoint().y());
    event->accept();
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (!dragging_ || !(event->buttons() & Qt::LeftButton)) {
      event->ignore();
      return;
    }
    owner_->UpdateDrag(this, event->globalPosition().toPoint().y());
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (SidebarLogEnabled()) {
      LogApp(std::string("侧栏分隔条松开 dragging=") +
             std::to_string(dragging_ ? 1 : 0) + " button=" +
             std::to_string(static_cast<int>(event->button())));
    }
    if (!dragging_) {
      event->ignore();
      return;
    }
    dragging_ = false;
    owner_->EndDrag(this);
    update();
    event->accept();
  }

 private:
  NavRail* owner_ = nullptr;
  Section* upper_ = nullptr;
  Section* lower_ = nullptr;
  SidebarSection upper_key_ = SidebarSection::kBookmarks;
  SidebarSection lower_key_ = SidebarSection::kTools;
  bool hover_ = false;
  bool dragging_ = false;
  bool locked_ = false;
};

// ---------------------------------------------------------------------------
// NavRail
// ---------------------------------------------------------------------------

NavRail::NavRail(QWidget* parent) : QWidget(parent) {
  setAttribute(Qt::WA_StyledBackground, false);

  const SidebarSection kinds[3] = {SidebarSection::kBookmarks,
                                   SidebarSection::kTools,
                                   SidebarSection::kNavigation};
  for (int i = 0; i < 3; ++i) {
    sections_[i] = new Section(this, kinds[i]);
    sections_[i]->hide();
  }
  for (int i = 0; i < 2; ++i) {
    dividers_[i] = new Divider(this);
    dividers_[i]->hide();
  }

  setFixedWidth(rail_width_);
  installEventFilter(this);
  // 主题切换时要重取颜色，否则停在旧主题的底色上。
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                   [this] { update(); });
  // 强调色变了要重设按钮图标色（ElaIconButton 缓存的是 QColor 属性）。
  ui::AttachAccentChangedHook(this, [this] { ApplyButtonAccent(); });
}

NavRail::~NavRail() = default;

NavRail::Section* NavRail::SectionFor(SidebarSection which) const {
  switch (which) {
    case SidebarSection::kBookmarks:
      return sections_[0];
    case SidebarSection::kTools:
      return sections_[1];
    case SidebarSection::kNavigation:
      return sections_[2];
  }
  return nullptr;
}

int NavRail::Scaled(int base) const { return ScaleBy(base, rail_width_); }

ElaIconButton* NavRail::AddButton(SidebarSection section,
                                  const std::string& id,
                                  ElaIconType::IconName icon,
                                  const QString& tip,
                                  const std::function<void()>& action,
                                  bool pinned_last) {
  Section* host = SectionFor(section);
  if (host == nullptr) {
    return nullptr;
  }
  auto* button = new ElaIconButton(icon, Scaled(kBaseIcon), Scaled(kBaseButton),
                                   Scaled(kBaseButton), host);
  // 图标换成 Windows 原生的 Fluent 字体。ElaIconButton 内部会判断系统里
  // 有没有这套字体，没有就自动回退到 ElaAwesome，不会出现方框。
  button->setFluentGlyph(ElaFluentIcon::GlyphFor(icon));
  button->setBorderRadius(Scaled(kBaseRadius));
  button->setToolTip(tip);
  button->setCursor(Qt::ArrowCursor);
  if (action) {
    QObject::connect(button, &QAbstractButton::clicked, button, action);
  }
  host->AddButton(button);
  button->installEventFilter(this);
  buttons_.push_back(RailButton{id, section, tip, button, pinned_last});
  ApplyButtonAccent();
  return button;
}

ElaIconButton* NavRail::AddPreparedButton(SidebarSection section,
                                          const std::string& id,
                                          ElaIconButton* button,
                                          const QString& tip,
                                          bool pinned_last) {
  Section* host = SectionFor(section);
  if (host == nullptr || button == nullptr) {
    return nullptr;
  }
  button->setBorderRadius(Scaled(kBaseRadius));
  button->setToolTip(tip);
  button->setCursor(Qt::ArrowCursor);
  host->AddButton(button);
  button->installEventFilter(this);
  buttons_.push_back(RailButton{id, section, tip, button, pinned_last});
  ApplyButtonAccent();
  return button;
}

int NavRail::ButtonPixelSize() const { return Scaled(kBaseButton); }

int NavRail::IconPixelSize() const { return Scaled(kBaseIcon); }

bool NavRail::SetButtonId(const std::string& old_id,
                          const std::string& new_id) {
  if (old_id == new_id) {
    return true;
  }
  if (FindButton(new_id) != nullptr) {
    return false;
  }
  RailButton* entry = FindButton(old_id);
  if (entry == nullptr) {
    return false;
  }
  entry->id = new_id;
  return true;
}

bool NavRail::RemoveButton(const std::string& id) {
  for (auto it = buttons_.begin(); it != buttons_.end(); ++it) {
    if (it->id != id) {
      continue;
    }
    ElaIconButton* button = it->button;
    // 拖动状态里存的是 vector 元素的地址，erase 之后必须清掉，
    // 否则下一次鼠标移动会踩到已经失效的条目。
    if (drag_button_ == &*it) {
      drag_button_ = nullptr;
      drop_target_ = nullptr;
      drag_button_active_ = false;
    } else if (drop_target_ == &*it) {
      drop_target_ = nullptr;
    }
    buttons_.erase(it);
    if (button != nullptr) {
      button->removeEventFilter(this);
      button->hide();
      button->deleteLater();
    }
    ApplyButtonOrder();
    Relayout();
    update();
    return true;
  }
  return false;
}

void NavRail::SetWeightsChangedCallback(
    std::function<void(const std::map<SidebarSection, double>&)> callback) {
  on_weights_ = std::move(callback);
}

void NavRail::SetOrderChangedCallback(
    std::function<void(SidebarSection, const std::vector<std::string>&,
                       const std::string&, const std::string&, bool)>
        callback) {
  on_order_ = std::move(callback);
}

void NavRail::SetOnLeft(bool on_left) {
  if (on_left_ == on_left) {
    return;
  }
  on_left_ = on_left;
  Relayout();
  update();
}

void NavRail::ApplySettings(const AppSettings& settings) {
  const int width = std::clamp(settings.sidebar_width, kMinRailWidth,
                               kMaxRailWidth);
  if (width != rail_width_) {
    rail_width_ = width;
    setFixedWidth(rail_width_);
  }
  on_left_ = settings.sidebar_on_left;
  locked_ = settings.sidebar_layout_locked;
  order_ = NormalizeOrder(settings);
  weights_ = NormalizeWeights(settings);

  tool_order_ =
      NormalizeItemOrder(settings.tool_order, KnownIds(SidebarSection::kTools));
  navigation_order_ = NormalizeNavigationOrder(
      settings.navigation_order, KnownIds(SidebarSection::kNavigation));
  hidden_tools_ = settings.hidden_tools;

  ApplyButtonMetrics();
  ApplyButtonOrder();
  if (SidebarLogEnabled()) {
    LogApp("侧栏按钮顺序 导航=" + JoinIds(navigation_order_) + " 工具=" +
           JoinIds(tool_order_) + " 隐藏=" + JoinIds(hidden_tools_));
  }
  Relayout();
  update();
}

std::vector<std::string> NavRail::KnownIds(SidebarSection which) const {
  std::vector<std::string> ids;
  for (const RailButton& entry : buttons_) {
    if (entry.section == which && !entry.pinned_last) {
      ids.push_back(entry.id);
    }
  }
  return ids;
}

NavRail::RailButton* NavRail::FindButton(const std::string& id) const {
  for (const RailButton& entry : buttons_) {
    if (entry.id == id) {
      return const_cast<RailButton*>(&entry);
    }
  }
  return nullptr;
}

// 按 ToolOrder / NavigationOrder 重排两段的按钮，并处理 HiddenTools。
// 书签段只有一个书签按钮，不在目录里，保持添加顺序。
void NavRail::ApplyButtonOrder() {
  auto hidden = [this](const std::string& id) {
    return std::find(hidden_tools_.begin(), hidden_tools_.end(), id) !=
           hidden_tools_.end();
  };
  struct SectionOrder {
    SidebarSection section;
    const std::vector<std::string>* order;
  };
  const SectionOrder sections[] = {
      {SidebarSection::kNavigation, &navigation_order_},
      {SidebarSection::kTools, &tool_order_},
  };
  for (const SectionOrder& spec : sections) {
    std::vector<ElaIconButton*> widgets;
    for (const std::string& id : *spec.order) {
      RailButton* entry = FindButton(id);
      if (entry == nullptr || entry->section != spec.section) {
        continue;
      }
      entry->button->setVisible(!hidden(id));
      widgets.push_back(entry->button);
    }
    // 「更多」这类固定末尾的按钮不参与排序，但总是显示。
    for (RailButton& entry : buttons_) {
      if (entry.section != spec.section || !entry.pinned_last) {
        continue;
      }
      entry.button->setVisible(true);
      widgets.push_back(entry.button);
    }
    Section* host = SectionFor(spec.section);
    if (host != nullptr) {
      host->SetButtons(widgets);
    }
  }
}

// 工具段高度装不下这么多按钮时，把靠后的收进「更多」菜单。
//
// 容量公式与旧版一致：可用高度除以「按钮 + 间距」，并给「更多」按钮
// 预留一个位置。分区高度在收纳完成后按实际可见的按钮计算。
void NavRail::ApplyOverflow(int capacity) {
  // 不能叫 slots —— Qt 的 Q_SLOTS 宏会把 `int slots = ...` 展开坏掉。
  const int room = std::max(0, capacity - 1);  // 1 个位置留给「更多」
  std::vector<std::string> next_overflow;
  int visible = 0;
  for (const std::string& id : tool_order_) {
    RailButton* entry = FindButton(id);
    if (entry == nullptr || entry->section != SidebarSection::kTools) {
      continue;
    }
    if (std::find(hidden_tools_.begin(), hidden_tools_.end(), id) !=
        hidden_tools_.end()) {
      continue;
    }
    if (visible < room) {
      entry->button->setVisible(true);
      ++visible;
    } else {
      entry->button->setVisible(false);
      next_overflow.push_back(id);
    }
  }
  if (next_overflow == overflow_tools_) {
    return;
  }
  overflow_tools_ = std::move(next_overflow);
  LogApp("侧栏工具溢出（容量 " + std::to_string(capacity) + "）: " +
         JoinIds(overflow_tools_));
}

std::vector<std::string> NavRail::OverflowToolIds() const {
  return overflow_tools_;
}

QString NavRail::ToolTitle(const std::string& id) const {
  for (const SidebarItemInfo& item : SidebarItemCatalog()) {
    if (id == item.id) {
      return QString::fromUtf8(item.label);
    }
  }
  for (const RailButton& entry : buttons_) {
    if (entry.id == id) {
      return entry.title;
    }
  }
  return QString::fromStdString(id);
}

void NavRail::ClickTool(const std::string& id) {
  RailButton* entry = FindButton(id);
  if (entry != nullptr && entry->button != nullptr) {
    entry->button->click();
  }
}

NavRail::RailButton* NavRail::ButtonAtGlobal(const QPoint& global) const {
  const QPoint local = mapFromGlobal(global);
  for (const RailButton& entry : buttons_) {
    if (entry.button == nullptr || entry.pinned_last ||
        entry.section == SidebarSection::kBookmarks ||
        !entry.button->isVisible()) {
      continue;
    }
    const QRect rect(entry.button->mapTo(this, QPoint(0, 0)),
                     entry.button->size());
    if (rect.contains(local)) {
      return const_cast<RailButton*>(&entry);
    }
  }
  return nullptr;
}

// 把 source 从当前顺序里摘出来，插到 target 的前面或后面。
// 只写内存里的顺序，落盘由 on_order_ 回调负责（qt_main 里接 SaveSettings）。
void NavRail::MoveItem(SidebarSection section, const std::string& source,
                       const std::string& target, bool after) {
  std::vector<std::string>* order = nullptr;
  if (section == SidebarSection::kNavigation) {
    order = &navigation_order_;
  } else if (section == SidebarSection::kTools) {
    order = &tool_order_;
  }
  if (order == nullptr || source == target) {
    return;
  }
  const auto source_it = std::find(order->begin(), order->end(), source);
  const auto target_it = std::find(order->begin(), order->end(), target);
  if (source_it == order->end() || target_it == order->end()) {
    return;
  }
  // 先记下 target 在「摘掉 source 之后」的位置，否则 source 在 target
  // 前面时索引会整体前移一位，拖到相邻位置会落到自己身上。
  const int target_index = static_cast<int>(target_it - order->begin());
  const bool source_before = source_it < target_it;
  order->erase(source_it);
  int insert_at = target_index - (source_before ? 1 : 0) + (after ? 1 : 0);
  insert_at = std::clamp(insert_at, 0, static_cast<int>(order->size()));
  order->insert(order->begin() + insert_at, source);

  ApplyButtonOrder();
  Relayout();
  update();
  LogApp(std::string("侧栏拖动排序 ") +
         (section == SidebarSection::kNavigation ? "导航" : "工具") + " " +
         source + (after ? " 到 " : " 前 ") + target + " → " +
         JoinIds(*order));
  if (on_order_) {
    on_order_(section, *order, source, target, after);
  }
}

bool NavRail::eventFilter(QObject* watched, QEvent* event) {
  if (watched == this && (event->type() == QEvent::Move ||
                         event->type() == QEvent::DevicePixelRatioChange)) {
    // A right-hand rail can move when only the window width changes. Its
    // physical pixel phase may change even though its own size stays fixed.
    Relayout();
    return false;
  }
  auto* button = qobject_cast<ElaIconButton*>(watched);
  if (button == nullptr || locked_) {
    return QWidget::eventFilter(watched, event);
  }
  RailButton* entry = nullptr;
  for (RailButton& candidate : buttons_) {
    if (candidate.button == button) {
      entry = &candidate;
      break;
    }
  }
  if (entry == nullptr || entry->pinned_last ||
      entry->section == SidebarSection::kBookmarks) {
    return QWidget::eventFilter(watched, event);
  }

  if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      drag_button_ = entry;
      drag_press_global_ = mouse->globalPosition().toPoint();
      drag_button_active_ = false;
      drop_target_ = nullptr;
    }
  } else if (event->type() == QEvent::MouseMove) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (drag_button_ == nullptr || !(mouse->buttons() & Qt::LeftButton)) {
      return QWidget::eventFilter(watched, event);
    }
    if (!drag_button_active_) {
      if ((mouse->globalPosition().toPoint() - drag_press_global_)
              .manhattanLength() < QApplication::startDragDistance()) {
        return QWidget::eventFilter(watched, event);
      }
      drag_button_active_ = true;
    }
    const QPoint global = mouse->globalPosition().toPoint();
    const SidebarSection section = drag_button_->section;
    const auto& order = section == SidebarSection::kNavigation
                            ? navigation_order_ : tool_order_;
    RailButton* first = nullptr;
    for (const auto& id : order) {
      auto* candidate = FindButton(id);
      if (candidate && candidate->section == section && candidate->button &&
          candidate->button->isVisible()) {
        first = candidate;
        break;
      }
    }

    RailButton* target = ButtonAtGlobal(global);
    bool after = false;
    if (target && target->section == section) {
      after = target != first ||
              target->button->mapFromGlobal(global).y() >= target->button->height() / 2;
    } else {
      target = nullptr;
      if (first) {
        // The gap and divider directly above this section are also a drop
        // target. A drag starting on the divider still resizes the sections.
        const QPoint local = mapFromGlobal(global);
        const int first_y = first->button->mapTo(this, QPoint()).y();
        int top = SectionFor(section)->y();
        for (const auto* divider : dividers_) {
          if (divider && divider->isVisible() && divider->lower_key() == section) {
            top = divider->y();
            break;
          }
        }
        if (local.x() >= 0 && local.x() < width() &&
            local.y() >= top && local.y() < first_y) {
          target = first;
        }
      }
    }
    if (target == drag_button_) target = nullptr;
    if (target != drop_target_ || after != drop_after_) {
      drop_target_ = target;
      drop_after_ = after;
      update();
    }
    // 拖动期间吞掉移动事件，避免按钮自己做 hover/按压动画。
    event->accept();
    return true;
  } else if (event->type() == QEvent::MouseButtonRelease) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (drag_button_ == nullptr || mouse->button() != Qt::LeftButton) {
      return QWidget::eventFilter(watched, event);
    }
    const bool active = drag_button_active_;
    RailButton* source = drag_button_;
    RailButton* target = drop_target_;
    const bool after = drop_after_;
    drag_button_ = nullptr;
    drag_button_active_ = false;
    drop_target_ = nullptr;
    drop_after_ = false;
    update();
    if (active) {
      if (target) MoveItem(source->section, source->id, target->id, after);
      // 这次松开是「放下」而不是「点击」：吞掉事件，并手动清掉 QPushButton
      // 的按压态（正常复位走的就是松开事件，这里不让它走）。
      button->setDown(false);
      event->accept();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void NavRail::ApplyButtonMetrics() {
  const int icon = Scaled(kBaseIcon);
  const int radius = Scaled(kBaseRadius);
  const int margin = Scaled(kBaseMargin);
  // Independent rounding can make the button one pixel wider than the column.
  const int button = std::max(1, std::min(Scaled(kBaseButton), rail_width_ - 2 * margin));
  const int spacing = Scaled(kBaseSpacing);

  for (Section* section : sections_) {
    if (section != nullptr) {
      section->SetMetrics(margin, spacing);
    }
  }

  for (RailButton& entry : buttons_) {
    ElaIconButton* widget = entry.button;
    if (widget == nullptr) {
      continue;
    }
    // 图标的像素尺寸藏在控件的 font 里（ElaIconButton 的绘制分支读
    // font().pixelSize()），换尺寸必须连字体一起改——只 setFixedSize
    // 会得到「大按钮配小图标」。
    QFont font = widget->font();
    font.setPixelSize(icon);
    widget->setFont(font);
    widget->setFixedSize(button, button);
    widget->setBorderRadius(radius);
  }
  ApplyButtonAccent();
}

void NavRail::ApplyButtonAccent() {
  // PrimaryNormal / PrimaryHover 就是 ApplyAccentColor 写回的强调色。
  // 直接拿强调色当墨色时浅色主题对比度太低，按明暗两套窗口底色各自
  // 调成可读的墨色；悬停目标对比度更高一档，鼠标移上去不会反而变淡。
  const QColor light_bg =
      eTheme->getThemeColor(ElaThemeType::Light, ElaThemeType::WindowBase);
  const QColor dark_bg =
      eTheme->getThemeColor(ElaThemeType::Dark, ElaThemeType::WindowBase);
  const QColor light_normal = ui::ReadableAccentInk(
      eTheme->getThemeColor(ElaThemeType::Light, ElaThemeType::PrimaryNormal),
      light_bg, 4.5);
  const QColor dark_normal = ui::ReadableAccentInk(
      eTheme->getThemeColor(ElaThemeType::Dark, ElaThemeType::PrimaryNormal),
      dark_bg, 4.5);
  const QColor light_hover_ink = ui::ReadableAccentInk(
      eTheme->getThemeColor(ElaThemeType::Light, ElaThemeType::PrimaryHover),
      light_bg, 5.5);
  const QColor dark_hover_ink = ui::ReadableAccentInk(
      eTheme->getThemeColor(ElaThemeType::Dark, ElaThemeType::PrimaryHover),
      dark_bg, 5.5);
  // ElaIconButton 在构造时就把悬停底色（BasicHoverAlpha）抄进了私有字段，
  // 之后改主题颜色不会自己跟上。强调色或明暗一变就重写一遍，工具段的
  // 悬浮底色才会和书签段一样带强调色。
  const QColor light_hover_bg =
      eTheme->getThemeColor(ElaThemeType::Light, ElaThemeType::BasicHoverAlpha);
  const QColor dark_hover_bg =
      eTheme->getThemeColor(ElaThemeType::Dark, ElaThemeType::BasicHoverAlpha);
  for (RailButton& entry : buttons_) {
    ElaIconButton* widget = entry.button;
    if (widget == nullptr) {
      continue;
    }
    widget->setLightIconColor(light_normal);
    widget->setDarkIconColor(dark_normal);
    widget->setLightHoverIconColor(light_hover_ink);
    widget->setDarkHoverIconColor(dark_hover_ink);
    widget->setLightHoverColor(light_hover_bg);
    widget->setDarkHoverColor(dark_hover_bg);
    widget->update();
  }
}

std::vector<NavRail::Section*> NavRail::VisibleSections() const {
  std::vector<Section*> visible;
  auto push_unique = [&visible](Section* section) {
    if (section == nullptr || !section->HasContent()) {
      return;
    }
    for (Section* existing : visible) {
      if (existing == section) {
        return;
      }
    }
    visible.push_back(section);
  };
  for (SidebarSection which : order_) {
    push_unique(SectionFor(which));
  }
  // order_ 里缺段（settings 被手改坏）时补在后面，别让按钮消失。
  for (Section* section : sections_) {
    push_unique(section);
  }
  return visible;
}

void NavRail::Relayout() {
  for (Section* section : sections_) {
    if (section != nullptr) {
      section->hide();
    }
  }
  for (Divider* divider : dividers_) {
    // 正在拖动的分隔条不能隐藏：hide() 会让 Qt 释放隐式鼠标抓取，
    // 后续的 move / release 就再也送不到它，拖动只走第一步就断。
    if (divider != nullptr && divider != drag_divider_) {
      divider->hide();
    }
  }

  const std::vector<Section*> visible = VisibleSections();
  if (visible.empty() || height() <= 0) {
    return;
  }

  const int margin = Scaled(kBaseMargin);
  const int divider_height = visible.size() > 1 ? Scaled(kBaseDivider) : 0;
  const int gaps = static_cast<int>(visible.size()) - 1;
  const int available =
      std::max(0, height() - margin * 2 - divider_height * gaps);

  std::vector<double> weights;
  weights.reserve(visible.size());
  double total_weight = 0.0;
  for (const auto* section : visible) {
    const auto found = weights_.find(section->which());
    const double weight = found == weights_.end() ? 1.0 : found->second;
    weights.push_back(weight);
    total_weight += weight;
  }

  // 工具段装不下时收进「更多」。容量按**权重分到的理想高度**算，不按
  // Distribute 之后的高度：后者保证每段不小于内容高度，按钮越多段越高，
  // 容量永远够用，溢出就成了死代码。旧版也是按星号行的 ActualHeight 算，
  // 内容超出就裁掉。
  for (size_t index = 0; index < visible.size(); ++index) {
    if (visible[index]->which() != SidebarSection::kTools) {
      continue;
    }
    const double ideal = total_weight > 0.0
                             ? available * weights[index] / total_weight
                             : available / static_cast<int>(visible.size());
    const int button = Scaled(kBaseButton);
    const int spacing = Scaled(kBaseSpacing);
    const int capacity =
        std::max(1, (static_cast<int>(ideal) - margin * 2 + spacing) /
                        (button + spacing));
    ApplyOverflow(capacity);
    break;
  }

  // Reordering temporarily exposes overflow buttons. Even when the overflow
  // list itself is unchanged, use the visibility after ApplyOverflow.
  std::vector<int> minimums;
  minimums.reserve(visible.size());
  for (const auto* section : visible) minimums.push_back(section->ContentHeight());
  const std::vector<int> heights = Distribute(weights, minimums, available);

  // 排查用：GRANCYPHER_LOG_SIDEBAR=1 时把每段和分隔条的实际位置打进日志。
  // 位置换算成**窗口客户区坐标**，因为模拟拖动时 PostMessage 的 lParam 就是
  // 这个坐标系，直接照着日志里的数投消息就能命中。
  static const bool log_sidebar = [] {
    wchar_t flag[4] = {};
    return ::GetEnvironmentVariableW(L"GRANCYPHER_LOG_SIDEBAR", flag, 4) > 0;
  }();
  QWidget* top = window();
  if (top == nullptr) {
    top = this;
  }

  // The visible strip includes the frame between the rail and window edge.
  // Find its center from physical pixel boundaries before converting to DIPs;
  // rounding half a one-DIP border to an integer shifts the entire column.
  const qreal ratio = devicePixelRatioF();
  const int rail_x = mapTo(top, QPoint(0, 0)).x();
  RECT native_client = {};
  const int outer_right = ::GetClientRect(reinterpret_cast<HWND>(top->winId()), &native_client)
      ? native_client.right : qRound(top->width() * ratio);
  const qreal visual_center = on_left_
      ? qRound((rail_x + width()) * ratio) / (2.0 * ratio)
      : (qRound(rail_x * ratio) + outer_right) / (2.0 * ratio);
  const qreal local_center = visual_center - rail_x;
  int y = margin;
  for (size_t index = 0; index < visible.size(); ++index) {
    visible[index]->setGeometry(0, y, width(), heights[index]);
    visible[index]->SetVisualCenter(local_center);
    visible[index]->show();
    if (log_sidebar) {
      const QPoint origin = visible[index]->mapTo(top, QPoint(0, 0));
      grancypher::LogApp(
          std::string("侧栏段 ") +
          std::to_string(static_cast<int>(visible[index]->which())) + " @ " +
          std::to_string(origin.x()) + "," + std::to_string(origin.y()) + " " +
          std::to_string(width()) + "x" + std::to_string(heights[index]));
    }
    y += heights[index];
    if (index + 1 >= visible.size()) {
      continue;
    }
    Divider* divider = dividers_[index];
    if (divider == nullptr) {
      continue;
    }
    divider->Bind(visible[index], visible[index]->which(), visible[index + 1],
                  visible[index + 1]->which());
    divider->SetLocked(locked_);
    divider->setGeometry(0, y, width(), divider_height);
    divider->setProperty("GrancypherIconOffsetX", local_center - (width() - 1) / 2.0);
    divider->update();
    divider->show();
    divider->raise();
    if (log_sidebar) {
      const QPoint origin = divider->mapTo(top, QPoint(0, 0));
      grancypher::LogApp(std::string("侧栏分隔条 ") + std::to_string(index) +
                         " @ " + std::to_string(origin.x()) + "," +
                         std::to_string(origin.y()) + " " +
                         std::to_string(width()) + "x" +
                         std::to_string(divider_height));
    }
    y += divider_height;
  }

  // 排查用：GRANCYPHER_SIDEBAR_SELFTEST=1 时，第一次布局完成后模拟
  // 「把第一条分隔条往上拖 150px」，把拖动前后的权重打进日志。
  //
  // 为什么需要这个：这台机器上做不了鼠标自动化——窗口在桌面上被别的窗口
  // 盖住（WindowFromPoint 命中的是别人的窗口），而 PostMessage / SendMessage
  // 投进 Qt 的鼠标消息不生效。所以只能直接调用拖动那三个入口，验证
  // 「像素差值 → 权重 → 重排 → 落盘」这条链。真实鼠标走的是同一段代码。
  static const bool selftest = [] {
    wchar_t flag[4] = {};
    return ::GetEnvironmentVariableW(L"GRANCYPHER_SIDEBAR_SELFTEST", flag, 4) > 0;
  }();
  static bool selftest_done = false;
  if (selftest && !selftest_done && dividers_[0] != nullptr &&
      dividers_[0]->isVisible()) {
    selftest_done = true;
    Divider* divider = dividers_[0];
    const QPoint center = divider->mapToGlobal(
        QPoint(divider->width() / 2, divider->height() / 2));
    LogApp("侧栏自检 拖动前 " + DescribeWeights(weights_));
    if (qgetenv("GRANCYPHER_SIDEBAR_SELFTEST") != "overflow") {
      BeginDrag(divider, center.y());
      UpdateDrag(divider, center.y() - 150);
      EndDrag(divider);
    }
    LogApp("侧栏自检 拖动后 " + DescribeWeights(weights_));
    if (qgetenv("GRANCYPHER_SIDEBAR_SELFTEST") == "overflow") {
      Section* tools = SectionFor(SidebarSection::kTools);
      Divider* tool_divider = nullptr;
      for (auto* candidate : dividers_)
        if (candidate && candidate->isVisible() &&
            (candidate->upper_key() == SidebarSection::kTools ||
             candidate->lower_key() == SidebarSection::kTools)) { tool_divider = candidate; break; }
      bool passed = tools && tool_divider;
      if (passed) {
        const int direction = tool_divider->upper_key() == SidebarSection::kTools ? -1 : 1;
        for (int round = 0; round < 2; ++round) {
          const int before = tools->height();
          const auto overflow_before = overflow_tools_.size();
          BeginDrag(tool_divider, 0); UpdateDrag(tool_divider, direction * 100000); EndDrag(tool_divider);
          const int small = tools->height();
          const auto hidden = overflow_tools_.size();
          passed = passed && small < before && hidden > overflow_before;
          BeginDrag(tool_divider, 0); UpdateDrag(tool_divider, -direction * 100000); EndDrag(tool_divider);
          passed = passed && tools->height() > small && overflow_tools_.size() < hidden;
        }
      }
      LogApp(std::string("侧栏收纳拖动自检 ") + (passed ? "PASS" : "FAIL"));
    }
  }

  // 排查用：GRANCYPHER_SIDEBAR_DRAG_TEST=source>target（或 source<target）
  // 时，第一次布局后往源按钮投一遍「按下 → 移动 → 松开」，验证
  // 按钮拖动排序这条路：事件过滤 → 顺序调整 → 回调落盘。
  static const std::string drag_test = [] {
    char buffer[256] = {};
    const DWORD length = ::GetEnvironmentVariableA(
        "GRANCYPHER_SIDEBAR_DRAG_TEST", buffer, sizeof(buffer));
    return length > 0 ? std::string(buffer, length) : std::string();
  }();
  static bool drag_test_done = false;
  if (!drag_test.empty() && !drag_test_done && isVisible()) {
    drag_test_done = true;
    QTimer::singleShot(0, this, [this] {
      const size_t split = drag_test.find_first_of("<>^");
      if (split == std::string::npos) {
        LogApp("侧栏拖动自检 参数应为 source>target、source<target 或 source^target");
        return;
      }
      const std::string source_id = drag_test.substr(0, split);
      const std::string target_id = drag_test.substr(split + 1);
      const bool after = drag_test[split] == '>';
      RailButton* source = FindButton(source_id);
      RailButton* target = FindButton(target_id);
      if (source == nullptr || target == nullptr || source == target) {
        LogApp("侧栏拖动自检 找不到按钮: " + source_id + " / " + target_id);
        return;
      }
      const QPoint from =
          source->button->mapToGlobal(source->button->rect().center());
      QPoint to = target->button->mapToGlobal(QPoint(
          target->button->width() / 2,
          after ? target->button->height() - 2 : 2));
      if (drag_test[split] == '^') {
        for (const auto* divider : dividers_) {
          if (divider && divider->isVisible() &&
              divider->lower_key() == target->section) {
            to = divider->mapToGlobal(divider->rect().center());
            break;
          }
        }
      }
      QMouseEvent press(QEvent::MouseButtonPress,
                        source->button->mapFromGlobal(from), from,
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(source->button, &press);
      QMouseEvent move(QEvent::MouseMove, source->button->mapFromGlobal(to),
                       to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(source->button, &move);
      QMouseEvent release(QEvent::MouseButtonRelease,
                          source->button->mapFromGlobal(to), to,
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(source->button, &release);
      LogApp("侧栏拖动自检结果 工具=" + JoinIds(tool_order_) +
             " 导航=" + JoinIds(navigation_order_));
    });
  }
}

void NavRail::BeginDrag(Divider* divider, int global_y) {
  if (locked_ || divider == nullptr) {
    return;
  }
  drag_divider_ = divider;
  drag_start_y_ = global_y;
  drag_start_upper_ = divider->upper() != nullptr ? divider->upper()->height() : 0;
  drag_start_lower_ = divider->lower() != nullptr ? divider->lower()->height() : 0;
  if (SidebarLogEnabled()) {
    LogApp("侧栏拖动开始 y=" + std::to_string(global_y) + " upper=" +
           std::to_string(drag_start_upper_) + " lower=" +
           std::to_string(drag_start_lower_));
  }
}

void NavRail::UpdateDrag(Divider* divider, int global_y) {
  if (locked_ || divider == nullptr || drag_divider_ != divider) {
    if (SidebarLogEnabled()) {
      LogApp("侧栏拖动忽略 y=" + std::to_string(global_y) + " locked=" +
             std::to_string(locked_ ? 1 : 0) + " divider=" +
             std::to_string(divider != nullptr ? 1 : 0) + " match=" +
             std::to_string(divider == drag_divider_ ? 1 : 0));
    }
    return;
  }
  Section* upper_section = divider->upper();
  Section* lower_section = divider->lower();
  if (upper_section == nullptr || lower_section == nullptr) {
    return;
  }
  const int pair_total = drag_start_upper_ + drag_start_lower_;
  if (pair_total <= 0) {
    return;
  }

  // Tools can overflow into More. Clamping to their currently visible content
  // prevents the drag from ever reaching the height that triggers overflow.
  const auto drag_minimum = [this](const Section* section) {
    return section->which() == SidebarSection::kTools
        ? Scaled(kBaseButton) + 2 * Scaled(kBaseMargin)
        : section->ContentHeight();
  };
  const int upper_min = drag_minimum(upper_section);
  const int lower_min = drag_minimum(lower_section);
  int upper = drag_start_upper_ + (global_y - drag_start_y_);
  upper = std::clamp(upper, upper_min, std::max(upper_min, pair_total - lower_min));
  if (SidebarLogEnabled()) {
    LogApp("侧栏拖动 y=" + std::to_string(global_y) + " upper=" +
           std::to_string(upper) + " min=" + std::to_string(upper_min) + "/" +
           std::to_string(lower_min) + " total=" + std::to_string(pair_total));
  }

  auto weight_of = [this](SidebarSection which) {
    const auto found = weights_.find(which);
    return found == weights_.end() ? 0.0 : found->second;
  };
  const double pair_weight =
      weight_of(divider->upper_key()) + weight_of(divider->lower_key());
  const double ratio =
      static_cast<double>(upper) / static_cast<double>(pair_total);
  weights_[divider->upper_key()] = pair_weight * ratio;
  weights_[divider->lower_key()] = pair_weight * (1.0 - ratio);

  Relayout();
}

void NavRail::EndDrag(Divider* divider) {
  if (drag_divider_ != divider) {
    if (SidebarLogEnabled()) {
      LogApp(std::string("侧栏拖动结束忽略 match=") +
             std::to_string(divider == drag_divider_ ? 1 : 0));
    }
    return;
  }
  drag_divider_ = nullptr;
  if (SidebarLogEnabled()) {
    LogApp("侧栏拖动结束 " + DescribeWeights(weights_));
  }
  if (on_weights_) {
    on_weights_(weights_);
  }
}

QPoint NavRail::PopupAnchor(const QWidget* button, int menu_width,
                            int menu_height) const {
  if (button == nullptr) {
    return QPoint();
  }
  return PopupAnchorForRect(
      QRect(button->mapToGlobal(QPoint(0, 0)), button->size()), menu_width,
      menu_height);
}

QPoint NavRail::PopupAnchorForRect(const QRect& global_rect, int menu_width,
                                   int menu_height) const {
  const QRect bounds(window()->mapToGlobal(QPoint(0, 0)), window()->size());
  const int x = on_left_ ? global_rect.right() + 5
                         : global_rect.left() - menu_width - 4;
  const int y = global_rect.top();
  return QPoint(std::clamp(x, bounds.left() + 4,
                          std::max(bounds.left() + 4, bounds.right() - menu_width - 3)),
                std::clamp(y, bounds.top() + 4,
                          std::max(bounds.top() + 4, bounds.bottom() - menu_height - 3)));
}

void NavRail::SetSectionContent(SidebarSection section, QWidget* widget) {
  Section* host = SectionFor(section);
  if (host == nullptr) {
    return;
  }
  host->SetContent(widget);
  if (widget != nullptr) {
    widget->show();
  }
  Relayout();
  update();
}

void NavRail::RefreshSections() {
  Relayout();
  update();
}

void NavRail::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  // 竖栏不铺自己的底色：直接透出窗口表面（普通模式是窗口渐变，Mica 时
  // 是系统材质），标题栏、竖栏和窗口边因此是同一块表面，不再分成三条。
  // 只在贴游戏区的一侧留一条很淡的分隔线。
  const int edge = on_left_ ? width() - 1 : 0;
  QColor line = ElaThemeColor(eTheme->getThemeMode(), BasicBorder);
  line.setAlpha(ui::Dark() ? 140 : 95);
  painter.setPen(line);
  painter.drawLine(edge, 0, edge, height() - 1);

  // 拖动排序时在目标按钮的上/下沿画一条 2px 的插入线，和旧版
  // DragOver 里改 BorderThickness 的提示一致。
  if (drag_button_active_ && drop_target_ != nullptr &&
      drop_target_->button != nullptr) {
    const QRect target(drop_target_->button->mapTo(this, QPoint(0, 0)),
                       drop_target_->button->size());
    QColor accent = ui::Role(ElaThemeType::BasicBorderHover);
    accent.setAlpha(ui::Dark() ? 235 : 210);
    painter.setPen(QPen(accent, 2));
    const int y = drop_after_ ? target.bottom() : target.top();
    painter.drawLine(target.left() + 2, y, target.right() - 2, y);
  }
}

void NavRail::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  Relayout();
}

}  // namespace grancypher
