#include "grancypher/host/network_diagnostics.h"
#include <memory>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtNetwork/QHostInfo>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkProxyFactory>
#include <QtNetwork/QTcpSocket>
namespace grancypher {
namespace {
class SystemProxyFactory : public QNetworkProxyFactory {
 public:
  QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override {
    return systemProxyForQuery(query);
  }
};
struct Batch : QObject {
  explicit Batch(QObject* parent) : QObject(parent) {}
  std::vector<EnvironmentCheck> results;
  std::vector<bool> completed;
  int pending = 0;
  std::function<void(std::vector<EnvironmentCheck>)> done;
  void Finish(size_t index, bool pass, QString detail) {
    if (completed[index]) return;
    completed[index] = true;
    results[index].status = pass ? "PASS" : "WARN";
    results[index].detail = detail.toStdString();
    if (--pending == 0) {
      QTimer::singleShot(0, this, [this] {
        auto callback = std::move(done);
        auto checks = std::move(results);
        deleteLater();
        callback(std::move(checks));
      });
    }
  }
};
}
void RunNetworkDiagnostics(QObject* owner,
    const std::vector<NetworkDiagnosticTarget>& targets,
    const QNetworkProxy& proxy, int timeout_ms,
    std::function<void(std::vector<EnvironmentCheck>)> done) {
  auto* batch = new Batch(owner);
  batch->done = std::move(done);
  batch->pending = static_cast<int>(targets.size() * 3);
  batch->completed.resize(batch->pending, false);
  for (const auto& target : targets) {
    for (const char* kind : {"DNS", "TCP", "HTTPS"}) {
      batch->results.push_back({"网络", (target.name + " " + kind).toStdString(),
          "WARN", "", "DNS/TCP 为直连；HTTP 响应不代表登录、游戏 API 或下载正常。"});
    }
  }
  if (targets.empty()) {
    QTimer::singleShot(0, batch, [batch] {
      auto callback = std::move(batch->done);
      batch->deleteLater();
      callback({});
    });
    return;
  }
  auto* manager = new QNetworkAccessManager(batch);
  if (proxy.type() == QNetworkProxy::DefaultProxy)
    manager->setProxyFactory(new SystemProxyFactory());
  else
    manager->setProxy(proxy);
  for (size_t i = 0; i < targets.size(); ++i) {
    const auto target = targets[i];
    const size_t base = i * 3;
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto* dns_timer = new QTimer(batch);
    dns_timer->setSingleShot(true);
    const int lookup = QHostInfo::lookupHost(target.url.host(), batch,
        [batch, base, target, timeout_ms, dns_timer, clock](const QHostInfo& info) {
      if (batch->completed[base]) return;
      dns_timer->stop();
      if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
        batch->Finish(base, false, "DNS 查询失败或无地址");
        batch->Finish(base + 1, false, "DNS 失败，跳过直连 TCP");
        return;
      }
      QStringList addresses;
      for (const auto& address : info.addresses()) addresses << address.toString();
      batch->Finish(base, true, addresses.join(", ") +
          QStringLiteral("；%1 ms").arg(clock->elapsed()));
      auto* socket = new QTcpSocket(batch);
      socket->setProxy(QNetworkProxy::NoProxy);
      auto* timer = new QTimer(socket);
      timer->setSingleShot(true);
      auto finish = [batch, base, socket, timer](bool pass, const QString& text) {
        if (batch->completed[base + 1]) return;
        timer->stop();
        batch->Finish(base + 1, pass, text);
        socket->abort();
        socket->deleteLater();
      };
      QObject::connect(socket, &QTcpSocket::connected, batch, [finish] {
        finish(true, "直连 TCP 已连接（DNS 首个地址）");
      });
      QObject::connect(socket, &QTcpSocket::errorOccurred, batch,
          [finish](QAbstractSocket::SocketError) { finish(false, "直连 TCP 连接失败"); });
      QObject::connect(timer, &QTimer::timeout, batch,
          [finish] { finish(false, "直连 TCP 超时"); });
      timer->start(timeout_ms);
      socket->connectToHost(info.addresses().first(),
          static_cast<quint16>(target.url.port(target.url.scheme() == "https" ? 443 : 80)));
    });
    QObject::connect(dns_timer, &QTimer::timeout, batch, [batch, base, lookup] {
      QHostInfo::abortHostLookup(lookup);
      batch->Finish(base, false, "DNS 查询超时");
      batch->Finish(base + 1, false, "DNS 超时，跳过直连 TCP");
    });
    dns_timer->start(timeout_ms);
    QNetworkRequest request(target.url);
    request.setRawHeader("User-Agent", "Grancypher-EnvironmentCheck/1.0");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    auto* reply = manager->head(request);
    auto* http_timer = new QTimer(reply);
    http_timer->setSingleShot(true);
    QObject::connect(http_timer, &QTimer::timeout, reply, [batch, base, reply] {
      batch->Finish(base + 2, false, "HTTP HEAD 超时");
      reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, batch,
        [batch, base, reply, http_timer] {
      http_timer->stop();
      const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
      // Do not include raw URL/proxy error strings: they can contain credentials.
      batch->Finish(base + 2, status >= 200 && status < 400,
          status ? QStringLiteral("HTTP %1；TLS 证书验证开启；不跟随重定向").arg(status)
                 : QStringLiteral("HTTP HEAD 失败（网络错误码 %1）").arg(int(reply->error())));
      reply->deleteLater();
    });
    http_timer->start(timeout_ms);
  }
}
}
