// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/ui_localization.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QGroupBox>
#include <QLabel>
#include <QLibraryInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QTimer>
#include <QObject>
#include <QStringList>
#include <QTabWidget>
#include <QTranslator>
#include <QWidget>

#include <memory>
#include <string>

#include "grancypher/core/localization.h"

namespace grancypher {
namespace {

AppLanguage g_language = AppLanguage::kSimplifiedChinese;

// QMessageBox 的「是/否」、QFileDialog 的「打开/取消」这些标准按钮走 Qt
// 自带的 qtbase_<locale>.qm，不经过 Localize()。不装这一层，中文界面里
// 弹框照样是英文 Yes / No。
std::unique_ptr<QTranslator> g_qt_translator;

void InstallQtStandardTranslator(AppLanguage language) {
  if (g_qt_translator != nullptr) {
    QCoreApplication::removeTranslator(g_qt_translator.get());
    g_qt_translator.reset();
  }
  const char* catalog = nullptr;
  switch (language) {
    case AppLanguage::kSimplifiedChinese:
      catalog = "qtbase_zh_CN";
      break;
    case AppLanguage::kTraditionalChinese:
      catalog = "qtbase_zh_TW";
      break;
    case AppLanguage::kJapanese:
      catalog = "qtbase_ja";
      break;
    case AppLanguage::kEnglish:
      return;
  }
  const QStringList directories{
      QCoreApplication::applicationDirPath() + QStringLiteral("/translations"),
      QLibraryInfo::path(QLibraryInfo::TranslationsPath)};
  for (const QString& directory : directories) {
    auto translator = std::make_unique<QTranslator>();
    if (translator->load(QString::fromLatin1(catalog), directory)) {
      QCoreApplication::installTranslator(translator.get());
      g_qt_translator = std::move(translator);
      return;
    }
  }
}

constexpr char kEpochProperty[] = "_grancypher_i18n_epoch";
constexpr char kPaintTextProperty[] = "_grancypher_i18n_paint_text";
constexpr char kPaintPendingProperty[] = "_grancypher_i18n_paint_pending";
int g_epoch = 1;

QString Translate(const QString& source) {
  return QString::fromStdString(
      Localize(source.toStdString(), g_language));
}

// 取「原文」，同时容忍控件文本被代码改过：如果当前值既不是原文、也不是
// 任一语言的译文，就把当前值当作新的原文（旧版 Value() 的同一套判断）。
QString LocalizedProperty(QObject* object,
                          const char* key,
                          const QString& current) {
  const QByteArray property =
      QStringLiteral("_grancypher_i18n_").toLatin1() + key;
  QString source = object->property(property.constData()).toString();
  bool refresh = source.isNull() && !current.isNull();
  if (!refresh && current != source) {
    refresh = current != QString::fromStdString(
                              Localize(source.toStdString(),
                                       AppLanguage::kTraditionalChinese)) &&
              current != QString::fromStdString(
                              Localize(source.toStdString(),
                                       AppLanguage::kEnglish)) &&
              current != QString::fromStdString(
                              Localize(source.toStdString(),
                                       AppLanguage::kJapanese));
  }
  if (refresh) {
    source = current;
    object->setProperty(property.constData(), source);
  }
  return Translate(source);
}

void ApplyCombo(QComboBox* combo) {
  if (combo->count() == 0) {
    return;
  }
  QStringList sources =
      combo->property("_grancypher_i18n_items").toStringList();
  if (sources.size() != combo->count()) {
    sources.clear();
    for (int i = 0; i < combo->count(); ++i) {
      sources << combo->itemText(i);
    }
  } else {
    for (int i = 0; i < combo->count(); ++i) {
      const QString current = combo->itemText(i);
      const QString source = sources.at(i);
      if (current != source &&
          current != QString::fromStdString(Localize(source.toStdString(), AppLanguage::kTraditionalChinese)) &&
          current != QString::fromStdString(Localize(source.toStdString(), AppLanguage::kEnglish)) &&
          current != QString::fromStdString(Localize(source.toStdString(), AppLanguage::kJapanese))) {
        sources[i] = current;
      }
    }
  }
  for (int i = 0; i < combo->count(); ++i) {
    const QString translated = Translate(sources.at(i));
    if (combo->itemText(i) != translated) {
      combo->setItemText(i, translated);
    }
  }
  combo->setProperty("_grancypher_i18n_items", sources);
}

// 只有显式标记过的列表才翻译（设置左侧导航这类固定条目）。书签、配置、
// 脚本列表都是用户数据，绝不能动。
void ApplyStaticList(QListWidget* list) {
  if (list->property("_grancypher_i18n_profile_rows").toBool()) {
    for (int i = 0; i < list->count(); ++i) {
      auto* item = list->item(i);
      const auto fields = item->data(Qt::UserRole + 100).toStringList();
      if (fields.isEmpty()) continue;
      QStringList marks;
      for (int j = 1; j < fields.size(); ++j) marks << Translate(fields[j]);
      const auto text = fields[0] + (marks.isEmpty() ? QString() :
          QStringLiteral("  (") + marks.join(QStringLiteral(" · ")) + ")");
      if (item->text() != text) item->setText(text);
    }
    return;
  }
  if (!list->property("_grancypher_i18n_static").toBool()) {
    return;
  }
  QStringList sources =
      list->property("_grancypher_i18n_items").toStringList();
  if (sources.size() != list->count()) {
    sources.clear();
    for (int i = 0; i < list->count(); ++i) {
      sources << list->item(i)->text();
    }
  }
  for (int i = 0; i < list->count(); ++i) {
    const QString translated = Translate(sources.at(i));
    if (list->item(i)->text() != translated) {
      list->item(i)->setText(translated);
    }
  }
  list->setProperty("_grancypher_i18n_items", sources);
}

void ApplyTabWidget(QTabWidget* tabs) {
  QStringList sources =
      tabs->property("_grancypher_i18n_tabs").toStringList();
  if (sources.size() != tabs->count()) {
    sources.clear();
    for (int i = 0; i < tabs->count(); ++i) {
      sources << tabs->tabText(i);
    }
  }
  for (int i = 0; i < tabs->count(); ++i) {
    const QString translated = Translate(sources.at(i));
    if (tabs->tabText(i) != translated) {
      tabs->setTabText(i, translated);
    }
  }
  tabs->setProperty("_grancypher_i18n_tabs", sources);
}

void ApplyObject(QObject* object) {
  if (object->property("_grancypher_i18n_skip").toBool()) return;
  if (auto* widget = qobject_cast<QWidget*>(object)) {
    const QString title = LocalizedProperty(widget, "title", widget->windowTitle());
    if (widget->windowTitle() != title && !widget->windowTitle().isNull()) {
      widget->setWindowTitle(title);
    }
    if (!widget->toolTip().isNull()) {
      const QString tip = LocalizedProperty(widget, "tip", widget->toolTip());
      if (widget->toolTip() != tip) {
        widget->setToolTip(tip);
      }
    }
    if (!widget->accessibleName().isEmpty()) {
      const QString name = LocalizedProperty(widget, "accessible_name", widget->accessibleName());
      if (widget->accessibleName() != name) widget->setAccessibleName(name);
    }
    if (!widget->accessibleDescription().isEmpty()) {
      const QString description = LocalizedProperty(widget, "accessible_description", widget->accessibleDescription());
      if (widget->accessibleDescription() != description) widget->setAccessibleDescription(description);
    }
    if (!widget->statusTip().isEmpty()) {
      const QString tip = LocalizedProperty(widget, "status_tip", widget->statusTip());
      if (widget->statusTip() != tip) widget->setStatusTip(tip);
    }
    if (!widget->whatsThis().isEmpty()) {
      const QString help = LocalizedProperty(widget, "help", widget->whatsThis());
      if (widget->whatsThis() != help) widget->setWhatsThis(help);
    }
  }
  if (auto* label = qobject_cast<QLabel*>(object)) {
    const QString text = LocalizedProperty(label, "text", label->text());
    if (label->text() != text && !label->text().isNull()) {
      label->setText(text);
    }
  }
  if (auto* button = qobject_cast<QAbstractButton*>(object)) {
    const QString text = LocalizedProperty(button, "text", button->text());
    if (button->text() != text && !button->text().isNull()) {
      button->setText(text);
    }
    // 设置页有些按钮的宽度是按中文文案量出来的；换成英文后文案变长，
    // 宽度不跟着变就会被省略号截断。标了 autosize 的按钮每次翻译后重算。
    if (button->property("_grancypher_i18n_autosize").toBool() &&
        !button->text().isEmpty()) {
      const int width =
          qMax(84, button->fontMetrics().horizontalAdvance(button->text()) +
                       36);
      if (button->minimumWidth() != width) {
        button->setMinimumWidth(width);
      }
    }
  }
  if (auto* group = qobject_cast<QGroupBox*>(object)) {
    const QString title = LocalizedProperty(group, "group", group->title());
    if (group->title() != title && !group->title().isNull()) {
      group->setTitle(title);
    }
  }
  if (auto* edit = qobject_cast<QLineEdit*>(object)) {
    const QString hint =
        LocalizedProperty(edit, "placeholder", edit->placeholderText());
    if (edit->placeholderText() != hint && !edit->placeholderText().isNull()) {
      edit->setPlaceholderText(hint);
    }
  }
  if (auto* combo = qobject_cast<QComboBox*>(object)) {
    ApplyCombo(combo);
  }
  if (auto* tabs = qobject_cast<QTabWidget*>(object)) {
    ApplyTabWidget(tabs);
  }
  if (auto* list = qobject_cast<QListWidget*>(object)) {
    ApplyStaticList(list);
  }
  if (auto* menu = qobject_cast<QMenu*>(object)) {
    for (QAction* action : menu->actions()) {
      const QString text = LocalizedProperty(action, "text", action->text());
      if (action->text() != text && !action->text().isNull()) {
        action->setText(text);
      }
    }
  }
  if (auto* bar = qobject_cast<QMenuBar*>(object)) {
    for (QAction* action : bar->actions()) {
      const QString text = LocalizedProperty(action, "text", action->text());
      if (action->text() != text && !action->text().isNull()) {
        action->setText(text);
      }
    }
  }
}

void ApplyTree(QWidget* root) {
  ApplyObject(root);
  const QObjectList children = root->children();
  for (QObject* child : children) {
    if (auto* widget = qobject_cast<QWidget*>(child)) {
      ApplyTree(widget);
    } else {
      ApplyObject(child);
    }
  }
}

void ApplyMenuActions(QWidget* root) {
  const QList<QAction*> actions = root->findChildren<QAction*>();
  for (QAction* action : actions) {
    if (action->isSeparator()) {
      continue;
    }
    const QString text = LocalizedProperty(action, "text", action->text());
    if (action->text() != text && !action->text().isNull()) {
      action->setText(text);
    }
  }
}

QString OwningText(QObject* object) {
  if (auto* label = qobject_cast<QLabel*>(object)) {
    return label->text();
  }
  if (auto* button = qobject_cast<QAbstractButton*>(object)) {
    return button->text();
  }
  if (auto* group = qobject_cast<QGroupBox*>(object)) {
    return group->title();
  }
  return QString();
}

// 只关心「有没有汉字」。日语译文、繁体译文也都含汉字，所以这不能用来
// 判断是否已翻译，只用来发现「文字又被代码写过」的控件。
bool HasHan(const QString& text) {
  for (const QChar ch : text) {
    const ushort code = ch.unicode();
    if ((code >= 0x4E00 && code <= 0x9FFF) ||
        (code >= 0x3000 && code <= 0x303F)) {
      return true;
    }
  }
  return false;
}

class UiLocalizationFilter : public QObject {
 public:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::Show) {
      if (auto* widget = qobject_cast<QWidget*>(watched)) {
        // 子控件随顶层窗口一起显示，只处理窗口本身与 QMenu，避免同一棵树
        // 被重复遍历几十次。QMenu 是独立弹出的窗口，需要单独处理。
        if (widget->isWindow() || qobject_cast<QMenu*>(widget) != nullptr) {
          ApplyUiLocalization(widget);
        } else if (qobject_cast<QLabel*>(watched) != nullptr ||
                   qobject_cast<QAbstractButton*>(watched) != nullptr ||
                   qobject_cast<QGroupBox*>(watched) != nullptr) {
          // 隐藏页里的控件直到切到该页才收到 Show。缓存统计这类异步结果
          // 常常在显示之前就写进控件，这里补翻一次才不会一直留着中文。
          ApplyObject(watched);
        }
      }
    } else if (event->type() == QEvent::UpdateRequest) {
      // 设置页的状态行、提示文字常常在 Show 之后才被代码改写（缓存统计、
      // 脚本依赖、备份结果……）。控件请求重绘时顺手翻一次：译文已经正确时
      // LocalizedProperty 不会再 setText，不会形成死循环。
      if (qobject_cast<QLabel*>(watched) != nullptr ||
          qobject_cast<QAbstractButton*>(watched) != nullptr ||
          qobject_cast<QGroupBox*>(watched) != nullptr) {
        ApplyObject(watched);
      }
    } else if (event->type() == QEvent::Paint) {
      // 有些控件（自定义绘制的 ElaText 等）在隐藏页里 setText 后既不发
      // UpdateRequest，也不重新显示，等真正画出来时中文已经在屏幕上了。
      // 画完这一帧后排一次翻译，下一帧就是译文；同一段文字只试一次。
      const QString current = OwningText(watched);
      if (HasHan(current) &&
          watched->property(kPaintTextProperty).toString() != current &&
          !watched->property(kPaintPendingProperty).toBool()) {
        watched->setProperty(kPaintTextProperty, current);
        watched->setProperty(kPaintPendingProperty, true);
        QPointer<QObject> guard(watched);
        QTimer::singleShot(0, watched, [guard] {
          if (guard == nullptr) {
            return;
          }
          guard->setProperty(kPaintPendingProperty, false);
          ApplyObject(guard);
        });
      }
    }
    return QObject::eventFilter(watched, event);
  }
};

}  // namespace

void InstallUiLocalization(AppLanguage language) {
  g_language = language;
  ++g_epoch;
  InstallQtStandardTranslator(language);
  static auto* filter = new UiLocalizationFilter();
  qApp->installEventFilter(filter);
}

void SetUiLanguage(AppLanguage language) {
  if (g_language == language) {
    return;
  }
  g_language = language;
  ++g_epoch;
  InstallQtStandardTranslator(language);
  const QWidgetList windows = QApplication::topLevelWidgets();
  for (QWidget* window : windows) {
    if (window != nullptr) {
      ApplyUiLocalization(window);
    }
  }
}

AppLanguage UiLanguage() {
  return g_language;
}

QString Tr(const char* source) {
  return QString::fromStdString(Localize(source, g_language));
}

void ApplyUiLocalization(QWidget* root) {
  if (root == nullptr) {
    return;
  }
  ApplyTree(root);
  ApplyMenuActions(root);
  root->setProperty(kEpochProperty, g_epoch);
}

}  // namespace grancypher
