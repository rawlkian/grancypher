// Combo boxes share the main window's popup menu, including theme and accent.
#ifndef GRANCYPHER_HOST_POPUP_COMBO_BOX_H_
#define GRANCYPHER_HOST_POPUP_COMBO_BOX_H_

#include <algorithm>
#include <ElaComboBox.h>
#include <QtCore/QPointer>
#include <QtGui/QActionGroup>
#include "grancypher/host/popup_menu.h"

namespace grancypher {
class PopupComboBox : public ElaComboBox {
 public:
  explicit PopupComboBox(QWidget* parent = nullptr) : ElaComboBox(parent) {}

  void showPopup() override {
    if (!count() || popup_) return;
    auto* menu = new QMenu(this);
    popup_ = menu;
    ui::PolishPopupMenu(menu);
    menu->setMinimumWidth(std::max(width(), 180));
    auto* group = new QActionGroup(menu);
    for (int i = 0; i < count(); ++i) {
      auto* action = menu->addAction(itemIcon(i), itemText(i));
      action->setCheckable(true);
      action->setChecked(i == currentIndex());
      action->setEnabled(model()->flags(model()->index(i, modelColumn(), rootModelIndex()))
                             .testFlag(Qt::ItemIsEnabled));
      group->addAction(action);
      if (i == currentIndex()) menu->setActiveAction(action);
      connect(action, &QAction::triggered, this, [this, i] {
        setCurrentIndex(i);
        Q_EMIT activated(i);
        Q_EMIT textActivated(itemText(i));
      });
    }
    connect(menu, &QMenu::aboutToHide, this, [this, menu] {
      popup_ = nullptr;
      menu->deleteLater();
    });
    menu->popup(mapToGlobal(QPoint(0, height() + 3)));
  }

  void hidePopup() override {
    if (popup_) popup_->close();
  }

 private:
  QPointer<QMenu> popup_;
};
}  // namespace grancypher
#endif
