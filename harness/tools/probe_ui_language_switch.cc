// Exercise live language changes without launching CEF or touching user data.
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QWidget>
#include <cstdio>
#include "grancypher/host/ui_localization.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QWidget window;
  QComboBox combo(&window);
  combo.addItems({QString::fromUtf8("默认"), QString::fromUtf8("开"), QString::fromUtf8("关")});
  QLabel label(QString::fromUtf8("未知"), &window);
  QLineEdit edit(&window);
  QListWidget profiles(&window);
  profiles.setProperty("_grancypher_i18n_profile_rows", true);
  auto* profile = new QListWidgetItem(&profiles);
  profile->setData(Qt::UserRole + 100,
      QStringList{QString::fromUtf8("用户书签名称"), QString::fromUtf8("当前")});
  edit.setText(QString::fromUtf8("用户书签名称"));
  edit.setAccessibleName(QString::fromUtf8("名称"));
  edit.setPlaceholderText(QString::fromUtf8("网址"));
  grancypher::InstallUiLocalization(grancypher::AppLanguage::kSimplifiedChinese);
  for (const auto language : {grancypher::AppLanguage::kEnglish,
                             grancypher::AppLanguage::kTraditionalChinese,
                             grancypher::AppLanguage::kJapanese,
                             grancypher::AppLanguage::kEnglish,
                             grancypher::AppLanguage::kSimplifiedChinese}) {
    grancypher::SetUiLanguage(language);
    grancypher::ApplyUiLocalization(&window);
    if (combo.itemText(0) != grancypher::Tr("默认") ||
        combo.itemText(1) != grancypher::Tr("开") ||
        combo.itemText(2) != grancypher::Tr("关") ||
        edit.accessibleName() != grancypher::Tr("名称") ||
        edit.placeholderText() != grancypher::Tr("网址") ||
        edit.text() != QString::fromUtf8("用户书签名称") ||
        profile->text() != QString::fromUtf8("用户书签名称  (") + grancypher::Tr("当前") + ")") return 1;
    label.setText(QString::fromUtf8("保存失败：无法写入书签文件：D:\\用户资料\\bookmarks.json"));
    grancypher::ApplyUiLocalization(&window);
    if (!label.text().contains(QString::fromUtf8("D:\\用户资料\\bookmarks.json"))) return 2;
    if (language == grancypher::AppLanguage::kEnglish &&
        label.text() != "Save failed: Cannot save bookmarks file: D:\\用户资料\\bookmarks.json") return 3;
  }
  std::puts("PASS: five language switches, combo items, accessibility, placeholders, dynamic errors and user data");
  return 0;
}
