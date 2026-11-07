// Run against an isolated browser's debug port to verify the asynchronous
// production GPU collector, including UI-loop progress during the request.
#include "grancypher/host/environment_report_host.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QTimer>
#include <cstdlib>
#include <iostream>

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  int ticks = 0;
  QTimer heartbeat;
  heartbeat.setInterval(1);
  QObject::connect(&heartbeat, &QTimer::timeout, [&] { ++ticks; });
  heartbeat.start();
  QTimer::singleShot(10000, &app, [&] { app.exit(2); });
  grancypher::CollectRuntimeGraphicsCheck(argc > 1 ? std::atoi(argv[1]) : 0,
      &app, [&](grancypher::EnvironmentCheck check) {
        std::cout << check.status << "|" << check.detail << "|ticks=" << ticks << std::endl;
        app.exit(0);
      });
  return app.exec();
}
