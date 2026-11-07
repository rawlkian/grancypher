#include "grancypher/host/network_diagnostics.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <cstdio>

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  if (app.arguments().contains("--live")) {
    grancypher::RunNetworkDiagnostics(&app, {
        {"game", QUrl("https://game.granbluefantasy.jp/")},
        {"cdn", QUrl("https://prd-game-a-granbluefantasy.akamaized.net/")},
        {"update", QUrl("https://api.github.com/repos/rawlkian/grancypher-release/releases/latest")},
        {"release", QUrl("https://github.com/rawlkian/grancypher-release/releases")}},
        QNetworkProxy(QNetworkProxy::DefaultProxy), 8000,
        [&](const auto& checks) {
          for (const auto& check : checks)
            std::printf("%s %s: %s\n", check.status.c_str(), check.name.c_str(), check.detail.c_str());
          app.quit();
        });
    return app.exec();
  }
  QTcpServer server;
  if (!server.listen(QHostAddress::LocalHost)) return 2;
  QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
    while (auto* socket = server.nextPendingConnection()) {
      QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
        const auto request = socket->readAll();
        if (request.contains("/stall")) return;
        if (request.contains("/302")) {
          socket->write("HTTP/1.1 302 Found\r\nLocation: /stall\r\nContent-Length: 0\r\n\r\n");
          socket->disconnectFromHost();
          return;
        }
        const bool fail = request.contains("/404");
        socket->write(fail ? "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"
                           : "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        socket->disconnectFromHost();
      });
    }
  });
  int beats = 0;
  QTimer heartbeat;
  QObject::connect(&heartbeat, &QTimer::timeout, &app, [&] { ++beats; });
  heartbeat.start(10);
  const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
  const QString bad_tls = QString("https://127.0.0.1:%1/plaintext").arg(server.serverPort());
  QTcpServer refused;
  if (!refused.listen(QHostAddress::LocalHost)) return 2;
  const QString closed_port = QString("http://127.0.0.1:%1/").arg(refused.serverPort());
  refused.close();
  bool cancelled_called = false;
  auto* cancelled_owner = new QObject(&app);
  grancypher::RunNetworkDiagnostics(cancelled_owner, {{"cancel", QUrl(base + "/stall")}},
      QNetworkProxy(QNetworkProxy::NoProxy), 500,
      [&](auto) { cancelled_called = true; });
  delete cancelled_owner;
  grancypher::RunNetworkDiagnostics(&app,
      {{"ok", QUrl(base + "/200")}, {"missing", QUrl(base + "/404")},
       {"timeout", QUrl(base + "/stall")}, {"bad-tls", QUrl(bad_tls)},
       {"refused", QUrl(closed_port)}, {"redirect", QUrl(base + "/302")}},
       QNetworkProxy(QNetworkProxy::NoProxy), 500,
      [&](const std::vector<grancypher::EnvironmentCheck>& checks) {
    bool good = checks.size() == 18 && beats > 0 && !cancelled_called;
    if (checks.size() == 18) {
      good &= checks[0].status == "PASS" && checks[1].status == "PASS";
      good &= checks[2].status == "PASS" && checks[5].status == "WARN";
      good &= checks[8].status == "WARN";
      good &= checks[11].status == "WARN";
      good &= checks[12].status == "PASS" && checks[13].status == "WARN";
      good &= checks[14].status == "WARN";
      good &= checks[17].status == "PASS" && checks[17].detail.find("302") != std::string::npos;
    }
    for (const auto& check : checks)
      std::printf("%s %s: %s\n", check.status.c_str(), check.name.c_str(), check.detail.c_str());
    std::puts(good ? "PASS: HEAD 200/302/404/timeout, no redirects, TLS failure, TCP refusal, responsive event loop, owner cancellation"
                   : "FAIL");
    app.exit(good ? 0 : 1);
  });
  QTimer::singleShot(5000, &app, [&] { app.exit(3); });
  return app.exec();
}
