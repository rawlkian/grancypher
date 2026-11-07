// Copyright 2026 Grancypher. All rights reserved.

#ifndef GRANCYPHER_HOST_SYSTEM_CURSOR_SPLITTER_H_
#define GRANCYPHER_HOST_SYSTEM_CURSOR_SPLITTER_H_

#include <QtWidgets/QSplitter>

namespace grancypher {

// Qt's SplitH/SplitV cursors use built-in artwork on Windows. Use the
// resize shapes so the platform loads the user's system cursor scheme.
class SystemCursorSplitter : public QSplitter {
 public:
  using QSplitter::QSplitter;

 protected:
  QSplitterHandle* createHandle() override {
    auto* handle = new QSplitterHandle(orientation(), this);
    handle->setCursor(orientation() == Qt::Horizontal ? Qt::SizeHorCursor
                                                     : Qt::SizeVerCursor);
    return handle;
  }
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SYSTEM_CURSOR_SPLITTER_H_
