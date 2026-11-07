#ifndef GRANCYPHER_HOST_EXTENSION_PREFERENCES_WATCH_H_
#define GRANCYPHER_HOST_EXTENSION_PREFERENCES_WATCH_H_
#include <QtCore/QObject>
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QFileInfo>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>
#include <QtCore/QThread>
#include <QtCore/QHash>
#include <QtCore/QTimer>
#include <functional>
#include <memory>
#include <vector>
namespace grancypher {
struct ExtensionPreferencesSnapshot { QString root; QJsonObject installed; };
// File notifications are rearmed after atomic replacement. A slow periodic
// fallback covers missing directories and missed filesystem notifications.
class ExtensionPreferencesWatch : public QObject {
 public:
  using Snapshots = std::vector<ExtensionPreferencesSnapshot>;
  ExtensionPreferencesWatch(QString profile, QObject* parent,
      std::function<void(const Snapshots&)> apply)
      : QObject(parent), profile_(std::move(profile)), apply_(std::move(apply)),
        watcher_(this), debounce_(this), fallback_(this) {
    debounce_.setSingleShot(true); debounce_.setInterval(100);
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this] { Request(); });
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { Request(); });
    connect(&debounce_, &QTimer::timeout, this, [this] { Read(); });
    connect(&fallback_, &QTimer::timeout, this, [this] { Request(); });
    fallback_.start(30000);
    Request();
  }
  void Request() { pending_ = true; if (!busy_) debounce_.start(); }
 private:
  void Read() {
    if (busy_) return;
    pending_ = false;
    QStringList files;
    for (const QString& suffix : {QString(), QStringLiteral("/Default")}) {
      const QString dir = profile_ + suffix;
      if (QFileInfo::exists(dir) && !watcher_.directories().contains(dir)) watcher_.addPath(dir);
      const QString file = dir + "/Secure Preferences";
      const QString extension_dir = dir + "/Extensions";
      if (QFileInfo::exists(extension_dir) && !watcher_.directories().contains(extension_dir))
        watcher_.addPath(extension_dir);
      if (QFileInfo::exists(file) && !watcher_.files().contains(file)) watcher_.addPath(file);
      files.push_back(file);
    }
    busy_ = true;
    auto result = std::make_shared<Snapshots>();
    auto missing_manifest = std::make_shared<bool>(false);
    auto* worker = QThread::create([files, result, missing_manifest, cache = content_cache_] {
      for (const auto& path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) continue;
        const QByteArray bytes = file.readAll();
        if (cache->contains(path) && cache->value(path).first == bytes) {
          result->push_back(cache->value(path).second);
          continue;
        }
        QJsonParseError error;
        const auto doc = QJsonDocument::fromJson(bytes, &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) continue;
        const auto extensions = doc.object().value("extensions").toObject();
        // An incomplete rewrite must not be interpreted as uninstalling all extensions.
        if (!extensions.value("settings").isObject()) continue;
        const QString root = QFileInfo(path).absolutePath() + "/Extensions";
        auto installed = extensions.value("settings").toObject();
        bool file_missing = false;
        for (auto it = installed.begin(); it != installed.end(); ++it) {
          auto entry = it.value().toObject();
          const int location = entry.value("location").toInt();
          const QString relative = entry.value("path").toString();
          if (relative.isEmpty() || location == 5 || location == 10) continue;
          const QString folder = QDir::isAbsolutePath(relative) ? relative : QDir(root).filePath(relative);
          const bool exists = QFileInfo::exists(folder + "/manifest.json");
          entry.insert("_grancypherManifestExists", exists);
          it.value() = entry;
          if (!exists) file_missing = true;
        }
        if (file_missing) *missing_manifest = true;
        else cache->insert(path, {bytes, {root, installed}});
        result->push_back({root, installed});
      }
    });
    connect(worker, &QThread::finished, this, [this, result, missing_manifest] {
      busy_ = false;
      if (!pending_) {
        for (const auto& snapshot : *result) {
          if (last_.value(snapshot.root) != snapshot.installed) {
            last_.insert(snapshot.root, snapshot.installed);
            apply_({snapshot});
          }
        }
      }
      if (pending_) debounce_.start();
      // Installation can publish preferences before its files are extracted.
      // Retry briefly, then rely on directory events and the slow fallback.
      else if (*missing_manifest && retries_++ < 10)
        QTimer::singleShot(500, this, [this] { Request(); });
      if (!*missing_manifest) retries_ = 0;
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
  }
  QString profile_;
  std::function<void(const Snapshots&)> apply_;
  QFileSystemWatcher watcher_;
  QTimer debounce_, fallback_;
  QHash<QString, QJsonObject> last_;
  using Cache = QHash<QString, QPair<QByteArray, ExtensionPreferencesSnapshot>>;
  std::shared_ptr<Cache> content_cache_ = std::make_shared<Cache>();
  bool pending_ = false, busy_ = false;
  unsigned retries_ = 0;
};
}
#endif
