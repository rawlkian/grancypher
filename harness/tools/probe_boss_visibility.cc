// Run with Qt runtime DLLs on PATH. Uses only this isolated test executable.
#include "grancypher/host/boss_visibility.h"
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtCore/QProcess>
#include <cstdio>

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  if (app.arguments().contains("--child")) {
    QWidget child;
    child.setWindowTitle("boss-child-process");
    child.show();
    return app.exec();
  }
  QDialog modal;
  bool modal_running = false;
  QTimer::singleShot(100, [&] { modal_running = true; modal.exec(); modal_running = false; });
  QWidget main, popup(nullptr, Qt::Tool), dialog(nullptr, Qt::Dialog), hidden;
  QWidget helper;
  main.show(); popup.show(); dialog.show();
  HWND native = CreateWindowExW(0,L"STATIC",L"boss-native-popup",WS_POPUP|WS_VISIBLE,
      10,10,160,100,reinterpret_cast<HWND>(main.winId()),nullptr,GetModuleHandleW(nullptr),nullptr);
  QProcess child;
  child.start(app.applicationFilePath(), {"--child"});
  if (!child.waitForStarted()) return 2;
  grancypher::BossVisibility boss(reinterpret_cast<HWND>(helper.winId()));
  QWidget* late = nullptr;
  QTimer::singleShot(800, [&] {
    boss.Toggle();
    late = new QWidget(nullptr, Qt::Tool);
    late->show();
  });
  int failures = 0;
  auto check = [&](bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr,"FAIL: %s\n",message); ++failures; }
  };
  auto visible_child = [&] {
    struct Scan { DWORD pid; bool visible = false; } scan{static_cast<DWORD>(child.processId())};
    EnumWindows([](HWND h, LPARAM data)->BOOL {
      auto& scan=*reinterpret_cast<Scan*>(data); DWORD pid=0; GetWindowThreadProcessId(h,&pid);
      if(pid==scan.pid && IsWindowVisible(h)) scan.visible=true; return TRUE;
    },reinterpret_cast<LPARAM>(&scan));
    return scan.visible;
  };
  QTimer::singleShot(1200,[&] {
    check(!IsWindowVisible(reinterpret_cast<HWND>(main.winId())) && !IsWindowVisible(reinterpret_cast<HWND>(popup.winId())) && !IsWindowVisible(reinterpret_cast<HWND>(dialog.winId())),"Qt windows hidden");
    check(!IsWindowVisible(native),"native owned popup hidden");
    check(!IsWindowVisible(reinterpret_cast<HWND>(late->winId())),"window opened while hidden is also hidden");
    check(!visible_child(),"other profile process hidden");
    check(modal_running, "hiding must not dismiss an exec modal dialog");
    boss.Toggle();
    check(IsWindowVisible(reinterpret_cast<HWND>(modal.winId())), "modal dialog restored");
    modal.reject();
    check(IsWindowVisible(reinterpret_cast<HWND>(main.winId())) && IsWindowVisible(reinterpret_cast<HWND>(popup.winId())) && IsWindowVisible(reinterpret_cast<HWND>(dialog.winId())),"Qt windows restored");
    check(IsWindowVisible(native),"native owned popup restored");
    check(late->isVisible(),"late window restored");
    check(visible_child(),"other profile process restored");
    check(!hidden.isVisible() && !helper.isVisible(),"previously hidden windows stay hidden");
    boss.Toggle();
    delete late;
    boss.Toggle();
    check(main.isVisible(),"destroyed window skipped on restore");
    DestroyWindow(native);
    child.kill(); child.waitForFinished();
    std::printf("Boss visibility regression: %d failures\n",failures);
    app.exit(failures ? 1 : 0);
  });
  return app.exec();
}
