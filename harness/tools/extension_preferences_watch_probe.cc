#include "grancypher/host/extension_preferences_watch.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QTemporaryDir>
#include <iostream>

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir dir;
  int updates = 0, ticks = 0;
  QString latest;
  const QString path = dir.path() + "/Secure Preferences";
  const auto write = [&](QByteArray bytes, bool atomic = false) {
    QFile file(atomic ? path + ".tmp" : path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) app.exit(3);
    file.write(bytes); file.close();
    if (atomic) { QFile::remove(path); file.rename(path); }
  };
  const auto payload = [](const char* id) {
    return QByteArray("{\"extensions\":{\"settings\":{\"") + id + "\":{}}}}";
  };
  grancypher::ExtensionPreferencesWatch watcher(dir.path(), &app,
      [&](const auto& snapshots) {
    ++updates; latest = snapshots.front().installed.keys().join(',');
  });
  QTimer heartbeat;
  QObject::connect(&heartbeat, &QTimer::timeout, [&] { ++ticks; });
  heartbeat.start(5);
  QTimer::singleShot(200, &app, [&] { write(payload("first")); });
  QTimer::singleShot(800, &app, [&] {
    if (updates != 1 || latest != "first") app.exit(4);
    watcher.Request(); // unchanged content must not be delivered again
  });
  QTimer::singleShot(1300, &app, [&] { write("{broken", true); });
  QTimer::singleShot(1900, &app, [&] {
    if (updates != 1 || latest != "first") app.exit(5);
    write(payload("second"), true);
  });
  QTimer::singleShot(2700, &app, [&] {
    if (updates != 2 || latest != "second" || ticks < 30) app.exit(6);
    else {
      std::cout << "PASS: create, atomic replace, malformed preservation, dedup, UI heartbeat\n";
      app.exit(0);
    }
  });
  QTimer::singleShot(5000, &app, [&] { app.exit(7); });
  return app.exec();
}
