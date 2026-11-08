#include "grancypher/host/extension_panel.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSet>

#include <algorithm>

namespace grancypher {
namespace {

// 不往这些目录里钻：要么是依赖，要么是构建产物，要么是版本库。
bool SkipDirectory(const QString& name) {
  static const QSet<QString> kSkip = {
      QStringLiteral("node_modules"), QStringLiteral(".git"),
      QStringLiteral("dist"),         QStringLiteral("build"),
      QStringLiteral(".vite"),        QStringLiteral("coverage"),
  };
  return kSkip.contains(name);
}

// 读 manifest 里声明的侧栏页面。没有就返回空。
QString ManifestPanelPath(const QString& folder) {
  QFile manifest(folder + QStringLiteral("/manifest.json"));
  if (!manifest.open(QIODevice::ReadOnly)) {
    return QString();
  }
  const QJsonDocument document = QJsonDocument::fromJson(manifest.readAll());
  manifest.close();
  if (!document.isObject()) {
    return QString();
  }
  const QJsonValue panel =
      document.object().value(QStringLiteral("side_panel"));
  if (!panel.isObject()) {
    return QString();
  }
  return panel.toObject().value(QStringLiteral("default_path")).toString();
}

int ScorePath(const QString& path, int depth) {
  // 比较时统一小写；`sidePanel` 和 `sidepanel` 要同等对待。
  const QString lower = path.toLower();
  int score = 0;
  if (lower.contains(QStringLiteral("sidepanel"))) {
    score += 100;
  } else if (lower.contains(QStringLiteral("side-panel"))) {
    score += 100;
  } else if (lower.contains(QStringLiteral("sidebar"))) {
    score += 90;
  } else if (lower.contains(QStringLiteral("panel"))) {
    score += 70;
  }
  // 弹窗（气泡）不是侧栏，排在后面。
  if (lower.contains(QStringLiteral("popup"))) {
    score -= 60;
  }
  // 战斗面板这类「往游戏页面上画」的也不是侧栏。
  if (lower.contains(QStringLiteral("combat")) ||
      lower.contains(QStringLiteral("overlay"))) {
    score -= 40;
  }
  // 根目录的 index.html 常见于「只有一个页面」的小扩展。
  if (lower == QStringLiteral("index.html")) {
    score += 30;
  }
  // 层级惩罚：src/views/sidePanel/main.html 是 3 层，正好。
  score -= depth * 2;
  return score;
}

}  // namespace

QList<ExtensionPanelCandidate> ListExtensionPanelPages(const QString& folder) {
  QList<ExtensionPanelCandidate> out;
  if (folder.isEmpty()) {
    return out;
  }
  QDir root(folder);
  if (!root.exists()) {
    return out;
  }

  const QString declared = ManifestPanelPath(folder);
  if (!declared.isEmpty()) {
    ExtensionPanelCandidate candidate;
    candidate.path = declared;
    candidate.score = 1000;
    candidate.from_manifest = true;
    out.append(candidate);
  }

  // 只扫 html；深度限到 5 层，再深的基本不会是界面入口。
  QDirIterator it(folder, {QStringLiteral("*.html")}, QDir::Files,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const QString absolute = it.next();
    const QString relative = root.relativeFilePath(absolute);
    const QStringList parts = relative.split(QLatin1Char('/'));
    bool skip = false;
    for (const QString& part : parts) {
      if (SkipDirectory(part)) {
        skip = true;
        break;
      }
    }
    if (skip || parts.size() > 5) {
      continue;
    }
    if (relative == declared) {
      continue;  // 已经按 manifest 加过一次了
    }
    ExtensionPanelCandidate candidate;
    candidate.path = relative;
    candidate.score = ScorePath(relative, parts.size() - 1);
    out.append(candidate);
  }

  std::stable_sort(out.begin(), out.end(),
                   [](const ExtensionPanelCandidate& a,
                      const ExtensionPanelCandidate& b) {
                     return a.score > b.score;
                   });
  return out;
}

QString FindExtensionPanelPage(const QString& folder) {
  const QList<ExtensionPanelCandidate> candidates =
      ListExtensionPanelPages(folder);
  // 分数为负说明只是「目录里有个 html」，不像界面入口；宁可不给。
  if (candidates.isEmpty() || candidates.first().score <= 0) {
    return QString();
  }
  return candidates.first().path;
}

bool IsTarouExtensionFolder(const QString& folder) {
  QFile file(folder + QStringLiteral("/manifest.json"));
  if (!file.open(QIODevice::ReadOnly)) return false;
  const QJsonObject manifest = QJsonDocument::fromJson(file.readAll()).object();
  QString name = manifest.value(QStringLiteral("name")).toString();
  if (name.startsWith(QStringLiteral("__MSG_")) && name.endsWith(QStringLiteral("__"))) {
    QFile messages(folder + QStringLiteral("/_locales/") +
        manifest.value(QStringLiteral("default_locale")).toString() + QStringLiteral("/messages.json"));
    if (messages.open(QIODevice::ReadOnly))
      name = QJsonDocument::fromJson(messages.readAll()).object().value(name.mid(6, name.size() - 8))
                 .toObject().value(QStringLiteral("message")).toString();
  }
  return name.compare(QStringLiteral("Tarou"), Qt::CaseInsensitive) == 0;
}

bool IsTarouPanelPage(const QString& path, const QString& query) {
  const QString normalized = path.startsWith('/') ? path.mid(1) : path;
  return normalized.compare(QStringLiteral("src/views/sidePanel/main.html"), Qt::CaseInsensitive) == 0 ||
      (normalized.compare(QStringLiteral("src/views/popup/main.html"), Qt::CaseInsensitive) == 0 &&
       query.startsWith(QStringLiteral("WindowPanel"), Qt::CaseInsensitive));
}

}  // namespace grancypher
