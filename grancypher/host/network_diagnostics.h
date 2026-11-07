#ifndef GRANCYPHER_HOST_NETWORK_DIAGNOSTICS_H_
#define GRANCYPHER_HOST_NETWORK_DIAGNOSTICS_H_
#include <functional>
#include <vector>
#include <QtCore/QObject>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkProxy>
#include "grancypher/core/environment_report.h"
namespace grancypher {
struct NetworkDiagnosticTarget { QString name; QUrl url; };
// UI-thread async operations. Destroying owner cancels the batch and callback.
// DNS/TCP are direct; HTTP HEAD uses the explicitly supplied proxy.
void RunNetworkDiagnostics(QObject* owner,
    const std::vector<NetworkDiagnosticTarget>& targets,
    const QNetworkProxy& proxy, int timeout_ms,
    std::function<void(std::vector<EnvironmentCheck>)> done);
}
#endif
