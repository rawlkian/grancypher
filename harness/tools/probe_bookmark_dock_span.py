"""Headless real-Qt regression for floating-bookmark/extension collision placement."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = r'''
#include <QApplication>
#include <cassert>
#include <iostream>
#include "grancypher/host/bookmark_dock_span.h"
int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QWidget owner(nullptr, Qt::FramelessWindowHint);
  owner.setGeometry(400, 100, 400, 500);
  owner.setProperty("GrancypherBookmarkAutoFlip", false);
  owner.setProperty("GrancypherBookmarkDockSpan", QRect(350,100,50,500));
  QWidget popup(nullptr, Qt::Tool | Qt::FramelessWindowHint);
  popup.setGeometry(340,150,180,100);
  new grancypher::BookmarkDockAvoider(&popup, &owner);
  assert(!popup.geometry().intersects(QRect(350,100,50,500)));
  assert(popup.x() == 170);
  popup.show(); app.processEvents();
  owner.setProperty("GrancypherBookmarkDockSpan", QRect()); app.processEvents();
  assert(popup.x() == 340); // Deferred Show/Move must preserve the original anchor.
  QWidget right(nullptr, Qt::Tool | Qt::FramelessWindowHint);
  right.setGeometry(780,150,180,100);
  owner.setProperty("GrancypherBookmarkDockSpan", QRect(800,100,50,500));
  new grancypher::BookmarkDockAvoider(&right, &owner);
  assert(right.x() == 850);
  owner.setProperty("GrancypherBookmarkDockSpan", QRect()); app.processEvents();
  assert(right.x() == 780);
  owner.setProperty("GrancypherBookmarkAutoFlip", true);
  owner.setProperty("GrancypherBookmarkDockSpan", QRect(800,100,50,500)); app.processEvents();
  assert(right.x() == 220);
  assert(!right.geometry().intersects(QRect(800,100,50,500)));
  QWidget other;
  other.setProperty("GrancypherBookmarkDockSpan", QRect(200,100,500,500));
  app.processEvents();
  assert(right.x() == 220); // A different owner's bookmark bar cannot move it.
  std::cout << "PASS: left/right avoidance, live updates, restored anchors, auto-flip, owner isolation\n";
}
'''


def main():
    run = Path(tempfile.mkdtemp(prefix='grancypher_dock_span_'))
    qt = Path(os.environ.get('QT_DIR', 'D:/Qt/6.8.3/mingw_64'))
    mingw = Path(os.environ.get('MINGW_BIN', 'D:/Qt/Tools/mingw1310_64/bin'))
    source = run / 'probe.cc'
    binary = run / 'probe.exe'
    source.write_text(SOURCE, encoding='utf-8')
    env = dict(os.environ)
    env['PATH'] = str(mingw) + os.pathsep + str(qt / 'bin') + os.pathsep + env['PATH']
    env['QT_QPA_PLATFORM'] = 'offscreen'
    env['QT_QPA_PLATFORM_PLUGIN_PATH'] = str(qt / 'plugins')
    command = [str(mingw / 'g++.exe'), '-std=c++20', str(source), '-I' + str(ROOT),
        '-I' + str(qt / 'include'), '-I' + str(qt / 'include/QtCore'),
        '-I' + str(qt / 'include/QtGui'), '-I' + str(qt / 'include/QtWidgets'),
        '-L' + str(qt / 'lib'), '-lQt6Widgets', '-lQt6Gui', '-lQt6Core', '-o', str(binary)]
    subprocess.run(command, env=env, check=True)
    subprocess.run([str(binary)], env=env, check=True)


if __name__ == '__main__':
    main()
