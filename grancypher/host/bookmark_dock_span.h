// Copyright 2026 Grancypher. All rights reserved.
#ifndef GRANCYPHER_HOST_BOOKMARK_DOCK_SPAN_H_
#define GRANCYPHER_HOST_BOOKMARK_DOCK_SPAN_H_
#include <QtCore/QDynamicPropertyChangeEvent>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QScreen>
#include <QtWidgets/QWidget>
#include <algorithm>
namespace grancypher {
// Occupied-strip coordination for owned extension windows. This changes only
// placement, never the popup or bookmark surface rendering.
class BookmarkDockAvoider : public QObject {
 public:
  BookmarkDockAvoider(QWidget* popup, QWidget* owner)
      : QObject(popup), popup_(popup), owner_(owner), desired_(popup->geometry()),
        applied_(popup->pos()) {
    popup->installEventFilter(this);
    owner->installEventFilter(this);
    Apply();
  }
 protected:
  bool eventFilter(QObject* object, QEvent* event) override {
    if (!popup_ || !owner_) return false;
    if (object == popup_ && !adjusting_ &&
        (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
      if (popup_->pos() != applied_) desired_.moveTopLeft(popup_->pos());
      desired_.setSize(popup_->size());
      Queue();
    }
    if (object == owner_ && event->type() == QEvent::DynamicPropertyChange &&
        static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "GrancypherBookmarkDockSpan") Queue();
    return false;
  }
 private:
  void Queue() {
    if (queued_) return;
    queued_ = true;
    QTimer::singleShot(0, this, [this] { queued_ = false; Apply(); });
  }
  void Apply() {
    if (!owner_ || !popup_) return;
    QRect place = desired_;
    const QRect span = owner_->property("GrancypherBookmarkDockSpan").toRect();
    if (!span.isEmpty() && span.intersects(place)) {
      const QRect owner = owner_->frameGeometry();
      const bool left = span.center().x() < owner.center().x();
      place.moveLeft(left ? span.left() - place.width() : span.right() + 1);
      if (owner_->property("GrancypherBookmarkAutoFlip").toBool() && owner_->screen()) {
        const QRect work = owner_->screen()->availableGeometry();
        if (place.left() < work.left() || place.right() > work.right())
          place.moveLeft(left ? owner.right() + 1 : owner.left() - place.width());
        place.moveLeft(std::clamp(place.left(), work.left(), std::max(work.left(), work.right() - place.width() + 1)));
      }
    }
    adjusting_ = true;
    applied_ = place.topLeft();
    popup_->move(place.topLeft());
    adjusting_ = false;
  }
  QPointer<QWidget> popup_, owner_;
  QRect desired_;
  QPoint applied_;
  bool adjusting_ = false, queued_ = false;
};
}  // namespace grancypher
#endif
