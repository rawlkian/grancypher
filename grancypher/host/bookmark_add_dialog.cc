// Copyright 2026 Grancypher. All rights reserved.
//
// 「收藏当前页面」对话框实现。设计说明见头文件。

#include "grancypher/host/bookmark_add_dialog.h"

#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtCore/QUrl>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <ElaCheckBox.h>
#include "grancypher/host/popup_combo_box.h"
#include <ElaLineEdit.h>
#include <ElaPushButton.h>
#include <ElaText.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

constexpr int kLabelPixelSize = 13;
constexpr int kHintPixelSize = 11;

}  // namespace

bool ShowAddBookmarkDialog(QWidget* parent,
                           BookmarkStore* store,
                           const std::string& title,
                           const std::string& url,
                           std::string* created_id,
                           const BookmarkCreationOptions& options) {
  if (store == nullptr) {
    return false;
  }

  ShellDialog dialog(parent);
  dialog.setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  dialog.setIsStayTop(false);
  dialog.setWindowTitle(QString::fromUtf8(options.manager ? (options.folder ? "新建文件夹" : "新建书签") : "收藏当前页面"));
  dialog.setIsFixedSize(true);
  dialog.setAppBarHeight(30);
  dialog.resize(400, options.folder ? 240 : 290);

  auto* root = new QVBoxLayout(&dialog);
  // 30 高的 AppBar 已由窗口边距让出，这里只留内容边距。
  root->setContentsMargins(16, 10, 16, 12);
  root->setSpacing(8);

  auto* form = new QFormLayout();
  form->setContentsMargins(0, 0, 0, 0);
  form->setHorizontalSpacing(10);
  form->setVerticalSpacing(7);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

  const auto label = [&dialog](const char* text) {
    return new ElaText(QString::fromUtf8(text), kLabelPixelSize, &dialog);
  };

  auto* title_edit = new ElaLineEdit(&dialog);
  title_edit->setAccessibleName(QString::fromUtf8("名称"));
  title_edit->setText(QString::fromStdString(title));
  title_edit->selectAll();
  form->addRow(label("名称"), title_edit);

  auto* url_edit = new ElaLineEdit(&dialog);
  url_edit->setAccessibleName(QString::fromUtf8("网址"));
  url_edit->setText(QString::fromStdString(url));
  if (!options.folder) form->addRow(label("网址"), url_edit);
  else url_edit->hide();

  auto* folder_combo = new PopupComboBox(&dialog);
  folder_combo->addItem(QString::fromUtf8("顶层"), QString());
  for (const BookmarkStore::Row& row : store->FlattenFolders()) {
    if (row.bookmark == nullptr) {
      continue;
    }
    const QString indent(static_cast<int>(row.depth), QChar(0x3000));
    folder_combo->addItem(indent + QString::fromStdString(row.bookmark->title),
                          QString::fromStdString(row.bookmark->id));
  }
  const int folder_index = folder_combo->findData(QString::fromStdString(options.parent_id));
  if (folder_index >= 0) folder_combo->setCurrentIndex(folder_index);
  form->addRow(label("文件夹"), folder_combo);
  root->addLayout(form);

  auto* sidebar_check =
      new ElaCheckBox(QString::fromUtf8("显示在侧边栏"), &dialog);
  sidebar_check->setChecked(true);
  root->addWidget(sidebar_check);

  auto* hint = new ElaText(QString(), kHintPixelSize, &dialog);
  hint->setWordWrap(true);
  // 错误色取主题的 StatusDanger，不要写死一个只有浅色主题能看的红。
  const auto error_style = [] {
    return QStringLiteral("color:%1;")
        .arg(ui::Role(ElaThemeType::StatusDanger).name());
  };
  hint->setStyleSheet(error_style());
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, hint,
                   [hint, error_style](ElaThemeType::ThemeMode) {
                     hint->setStyleSheet(error_style());
                   });
  root->addWidget(hint);
  root->addStretch(1);

  auto* actions = new QWidget(&dialog);
  auto* actions_row = new QHBoxLayout(actions);
  actions_row->setContentsMargins(0, 0, 0, 0);
  actions_row->setSpacing(8);
  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), actions);
  auto* accept = new ElaPushButton(QString::fromUtf8(options.manager ? "新建" : "收藏"), actions);
  cancel->setMinimumWidth(96);
  accept->setMinimumWidth(96);
  actions_row->addStretch(1);
  actions_row->addWidget(cancel);
  actions_row->addWidget(accept);
  root->addWidget(actions);

  std::string created;
  QObject::connect(cancel, &QAbstractButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(accept, &QAbstractButton::clicked, &dialog, [&] {
    const QString name = title_edit->text().trimmed();
    if (name.isEmpty()) {
      hint->setText(QString::fromUtf8("名称不能为空。"));
      return;
    }
    const QString address = url_edit->text().trimmed();
    const QUrl parsed(address);
    if (!options.folder && (!parsed.isValid() ||
        (parsed.scheme() != QLatin1String("http") &&
         parsed.scheme() != QLatin1String("https")))) {
      hint->setText(QString::fromUtf8("请输入有效的 HTTP 或 HTTPS 网址。"));
      return;
    }
    Bookmark draft;
    draft.title = name.toStdString();
    draft.is_folder = options.folder;
    draft.url = options.folder ? std::string() : address.toStdString();
    draft.show_in_sidebar = sidebar_check->isChecked();
    // 不写 icon_color：留空表示跟随当前强调色。以前这里把当时的强调色烤进
    // 数据，换色以后新收藏的书签还是旧蓝。
    const QString parent_id = folder_combo->currentData().toString();
    if (!parent_id.isEmpty()) {
      draft.parent_id = parent_id.toStdString();
    }
    std::string error;
    created = store->Add(draft, &error);
    if (created.empty()) {
      hint->setText(QString::fromStdString(error));
      return;
    }
    dialog.accept();
  });

  if (parent != nullptr && parent->window() != nullptr) {
    const QRect parent_rect = parent->window()->frameGeometry();
    dialog.move(parent_rect.center() -
                QPoint(dialog.width() / 2, dialog.height() / 2));
  }

  title_edit->setFocus();
  if (dialog.exec() != QDialog::Accepted) {
    return false;
  }
  if (created_id != nullptr) {
    *created_id = created;
  }
  return true;
}

}  // namespace grancypher
