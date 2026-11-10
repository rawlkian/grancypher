// Copyright 2026 Grancypher. All rights reserved.
//
// 书签图标绘制。规则来源见头文件注释。

#include "grancypher/host/bookmark_visuals.h"

#include <algorithm>
#include <cmath>

#include <QColor>
#include <QFileInfo>
#include <QFont>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QUrl>

#include <ElaTheme.h>
#include <ElaFluentIcon.h>

#include "grancypher/host/host_log.h"
#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

// 旧版 BookmarkTextIcon 的光栅边长。只用来把「3.5px 描边」换算成比例。
constexpr double kRasterResolution = 96.0;
// 描边在 96px 光栅里占最外 3.5px。
constexpr double kRasterBorder = 3.5;
// 圆角半径 = 边长 * 0.23。
constexpr double kCornerRatio = 0.23;

// 图标底色。空值 = 「没为这条书签单独挑过颜色」，跟随当前强调色。
//
// 旧版建书签时把**当时**的强调色写死进 IconColor，默认值就是
// kDefaultAccentColor(#88AEE0)，所以老数据里这一档同样表示「跟随主题」——
// 否则改了强调色之后，没挑过色的图标会齐刷刷停在旧蓝。代价是色板里的
// 「晴空蓝」正好也是 #88AEE0：在强调色不是晴空蓝的时候，刻意选它的书签会
// 被一起带成强调色。
QColor ParseAccent(const std::string& hex) {
  const QString text = QString::fromStdString(hex).trimmed();
  const bool follows_theme = text.isEmpty() ||
                             text.compare(QLatin1String(kDefaultAccentColor),
                                          Qt::CaseInsensitive) == 0;
  if (!follows_theme && text.size() == 7 && text.at(0) == QLatin1Char('#')) {
    bool ok = false;
    const uint rgb = text.mid(1).toUInt(&ok, 16);
    if (ok) {
      return QColor(static_cast<int>((rgb >> 16) & 0xFF),
                    static_cast<int>((rgb >> 8) & 0xFF),
                    static_cast<int>(rgb & 0xFF));
    }
  }
  // PrimaryNormal 就是 ApplyAccentColor 写回的强调色；换色时它会对所有控件
  // 调 update()，所以这里在绘制时读一次就够，不用另挂钩子。
  return ui::Role(ElaThemeType::PrimaryNormal);
}

QColor Blend(const QColor& color, double strength, const QColor& basis) {
  const auto mix = [strength](int a, int b) {
    return static_cast<int>(
        std::lround(a * strength + b * (1.0 - strength)));
  };
  return QColor(mix(color.red(), basis.red()),
                mix(color.green(), basis.green()),
                mix(color.blue(), basis.blue()));
}

// 保留强调色的色相与饱和度，只把明度换成 |lightness|（0~1）。
//
// 首字图标用：三档明度是从旧版 ColorfulIcons.BookmarkInitials 写死的蓝反推的
// （底 94% / 描边 81% / 字 37%）。拿默认强调色 #88AEE0 走 Qt 的整数量化 HSL
// 代回去得到 (231,239,249)/(179,203,235)/(39,87,149)，和旧版的
// (230,238,250)/(181,204,231)/(49,92,139) 最大差 10/255，16px 上看不出区别，
// 所以默认皮肤没有变化；深色主题按文字图标那一组的明度镜像取 36% / 66% / 83%。
QColor ToneAtLightness(const QColor& accent, double lightness) {
  int hue = 0;
  int saturation = 0;
  int existing_lightness = 0;
  int alpha = 255;
  accent.getHsl(&hue, &saturation, &existing_lightness, &alpha);
  const int target =
      std::clamp(static_cast<int>(std::lround(lightness * 255.0)), 0, 255);
  return QColor::fromHsl(hue, saturation, target, alpha);
}

// 按 UTF-16 数「字素」：代理对算一个。中文/日文全是 BMP，够用了。
int GraphemeCount(const QString& text) {
  int count = 0;
  for (int i = 0; i < text.size(); ++i) {
    if (text.at(i).isHighSurrogate() && i + 1 < text.size()) {
      ++i;
    }
    ++count;
  }
  return count;
}

// 取前 |n| 个字素的结束下标（UTF-16 单位数）。
int GraphemeSplit(const QString& text, int n) {
  int count = 0;
  for (int i = 0; i < text.size(); ++i) {
    if (text.at(i).isHighSurrogate() && i + 1 < text.size()) {
      ++i;
    }
    if (++count == n) {
      return i + 1;
    }
  }
  return text.size();
}

QRectF SquareIn(const QRectF& rect) {
  const double side = std::min(rect.width(), rect.height());
  return QRectF(rect.center().x() - side / 2.0,
                rect.center().y() - side / 2.0, side, side);
}

QPixmap TrimTransparentPadding(const QPixmap& pixmap) {
  if (!pixmap.hasAlphaChannel()) {
    return pixmap;
  }
  const QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
  int left = image.width();
  int top = image.height();
  int right = -1;
  int bottom = -1;
  for (int y = 0; y < image.height(); ++y) {
    const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for (int x = 0; x < image.width(); ++x) {
      if (qAlpha(row[x]) != 0) {
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x);
        bottom = y;
      }
    }
  }
  const QRect bounds(QPoint(left, top), QPoint(right, bottom));
  return bounds.isValid() && bounds != pixmap.rect() ? pixmap.copy(bounds)
                                                     : pixmap;
}

QFont IconFont(double pixel_size) {
  // 旧版 CreateFont 用的是 "Microsoft YaHei" + 600 粗。
  QFont font(QStringLiteral("Microsoft YaHei"));
  font.setWeight(QFont::DemiBold);
  font.setPixelSize(std::max(1, static_cast<int>(std::lround(pixel_size))));
  return font;
}

// 文字图标：圆角方块 + 描边 + 字。旧版 BookmarkTextIcon 的等价实现。
void PaintTextIcon(QPainter* painter, const QRectF& rect, const QString& glyphs,
                   const std::string& color_hex, bool dark) {
  const int count = GraphemeCount(glyphs);
  if (count <= 0) {
    return;
  }
  const QColor accent = ParseAccent(color_hex);
  // 三档混合系数（深色主题那一列是旧版 dark 分支的原值）。
  const QColor background = Blend(
      accent, dark ? 0.35 : 0.24, dark ? QColor(33, 43, 57) : QColor(255, 255, 255));
  const QColor ink = Blend(
      accent, dark ? 0.58 : 0.54, dark ? QColor(255, 255, 255) : QColor(25, 41, 61));
  const QColor border = Blend(
      accent, dark ? 0.80 : 0.68,
      dark ? QColor(100, 126, 156) : QColor(96, 130, 167));

  const QRectF box = SquareIn(rect);
  const double side = box.width();
  const double radius = side * kCornerRatio;
  const double pen_width =
      std::max(1.0, side * (kRasterBorder / kRasterResolution));

  painter->save();
  painter->setRenderHint(QPainter::Antialiasing, true);
  painter->setRenderHint(QPainter::TextAntialiasing, true);

  // 描边画在框内侧，所以向内收半个笔宽。
  const QRectF inner = box.adjusted(pen_width / 2.0, pen_width / 2.0,
                                    -pen_width / 2.0, -pen_width / 2.0);
  painter->setBrush(background);
  painter->setPen(QPen(border, pen_width));
  painter->drawRoundedRect(inner, std::max(0.0, radius - pen_width / 2.0),
                           std::max(0.0, radius - pen_width / 2.0));

  // 字号档位：1 字 .65 / 2 字 .40 / 3 字 .38 / 4 字 .39。
  double ratio = 0.39;
  if (count == 1) {
    ratio = 0.65;
  } else if (count == 2) {
    ratio = 0.40;
  } else if (count == 3) {
    ratio = 0.38;
  }
  painter->setFont(IconFont(side * ratio));
  painter->setPen(ink);

  if (count <= 2) {
    painter->drawText(box, Qt::AlignCenter, glyphs);
  } else {
    // 3 字：上 1 下 2；4 字：上 2 下 2。两行分别占 8%~52% 与 48%~92%。
    const int split = GraphemeSplit(glyphs, count == 3 ? 1 : 2);
    const QRectF upper(box.left(), box.top() + side * 0.08, side,
                       side * (0.52 - 0.08));
    const QRectF lower(box.left(), box.top() + side * 0.48, side,
                       side * (0.92 - 0.48));
    painter->drawText(upper, Qt::AlignCenter, glyphs.left(split));
    painter->drawText(lower, Qt::AlignCenter, glyphs.mid(split));
  }
  painter->restore();
}

// 首字图标：旧版是三档写死的蓝（#E6EEFA / #B5CCE7 / #315C8B），完全不读
// 书签自己的颜色，所以换强调色时这一类图标一动不动。现在按 ToneAtLightness
// 从强调色取同样的三档明度，默认皮肤下看不出区别，其他强调色跟着走。
void PaintInitialsIcon(QPainter* painter, const QRectF& rect,
                       const QString& initials, const std::string& color_hex,
                       bool dark) {
  if (initials.isEmpty()) {
    return;
  }
  const QColor accent = ParseAccent(color_hex);
  const QRectF box = SquareIn(rect);
  const double side = box.width();
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing, true);
  painter->setRenderHint(QPainter::TextAntialiasing, true);
  painter->setBrush(ToneAtLightness(accent, dark ? 0.36 : 0.94));
  painter->setPen(QPen(ToneAtLightness(accent, dark ? 0.66 : 0.81),
                       std::max(0.5, side * 0.03)));
  const double radius = side * 0.28;
  painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
  painter->setFont(IconFont(side * (GraphemeCount(initials) > 1 ? 0.43 : 0.58)));
  painter->setPen(ToneAtLightness(accent, dark ? 0.83 : 0.37));
  painter->drawText(box, Qt::AlignCenter, initials);
  painter->restore();
}

// Default folders share the exact legacy contour with toolbar previews.
void PaintFolderIcon(QPainter* painter, const QRectF& rect,
                     const std::string& color_hex, bool /*dark*/) {
  ElaFluentIcon::PaintLegacyTool(*painter, ElaIconType::Folder,
                                SquareIn(rect), ParseAccent(color_hex));
}

bool IsRemote(const std::string& source) {
  const QString text = QString::fromStdString(source);
  return text.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
         text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
}

}  // namespace

std::string NormalizeIconText(const std::string& text) {
  const QString source = QString::fromStdString(text).trimmed();
  if (source.isEmpty()) {
    return std::string();
  }
  if (GraphemeCount(source) <= 4) {
    return source.toStdString();
  }
  return source.left(GraphemeSplit(source, 4)).toStdString();
}

std::string BookmarkInitials(const std::string& title) {
  const QString trimmed = QString::fromStdString(title).trimmed();
  if (trimmed.isEmpty()) {
    return "?";
  }
  const int first_end = GraphemeSplit(trimmed, 1);
  const QString first = trimmed.left(first_end);
  const uint code = first.at(0).unicode();
  // 旧版的范围：CJK 统一表意文字、韩文音节、CJK 兼容表意、全角符号。
  const bool wide = (code >= 0x2E80 && code <= 0x9FFF) ||
                    (code >= 0xAC00 && code <= 0xD7AF) ||
                    (code >= 0xF900 && code <= 0xFAFF) ||
                    (code >= 0xFF01 && code <= 0xFF60);
  if (wide) {
    return first.toStdString();
  }
  const int second_end = GraphemeSplit(trimmed, 2);
  return trimmed.left(second_end).toStdString();
}

BookmarkIconCache::BookmarkIconCache()
    : network_(new QNetworkAccessManager()) {
  QObject::connect(
      network_, &QNetworkAccessManager::finished, network_,
      [this](QNetworkReply* reply) {
        if (reply == nullptr) {
          return;
        }
        const QString url = reply->url().toString();
        const std::string key = url.toStdString();
        pending_.erase(key);
        if (reply->error() == QNetworkReply::NoError) {
          QPixmap pixmap;
          if (pixmap.loadFromData(reply->readAll())) {
            images_[key] = TrimTransparentPadding(pixmap);
            NotifyObservers();
          } else {
            failed_.insert(key);
            LogApp("书签图标不是有效图片: " + key);
          }
        } else {
          failed_.insert(key);
          LogApp("书签图标下载失败: " + key + " → " +
                 reply->errorString().toStdString());
        }
        reply->deleteLater();
      });
}

BookmarkIconCache::~BookmarkIconCache() {
  // 网络请求是异步的，回调里捕获了 this。先断掉信号再删，避免删完还回调。
  if (network_ != nullptr) {
    QObject::disconnect(network_, nullptr, nullptr, nullptr);
    network_->deleteLater();
    network_ = nullptr;
  }
}

int BookmarkIconCache::AddObserver(std::function<void()> callback) {
  const int token = next_observer_id_++;
  observers_[token] = std::move(callback);
  return token;
}

void BookmarkIconCache::RemoveObserver(int token) {
  observers_.erase(token);
}

void BookmarkIconCache::NotifyObservers() {
  // 拷一份再遍历：回调里可能会加/删观察者（重排控件时）。
  const auto snapshot = observers_;
  for (const auto& entry : snapshot) {
    if (entry.second) {
      entry.second();
    }
  }
}

QPixmap BookmarkIconCache::SourcePixmap(const std::string& source) {
  if (source.empty()) {
    return QPixmap();
  }
  const auto cached = images_.find(source);
  if (cached != images_.end()) {
    return cached->second;
  }
  if (failed_.count(source) != 0) {
    return QPixmap();
  }
  if (IsRemote(source)) {
    RequestRemote(source);
    return QPixmap();
  }
  // 本地文件。旧版支持 file:// 与普通路径，这里两种都认。
  QString path = QString::fromStdString(source);
  if (path.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)) {
    path = QUrl(path).toLocalFile();
  }
  if (!QFileInfo::exists(path)) {
    failed_.insert(source);
    return QPixmap();
  }
  QPixmap pixmap;
  if (!pixmap.load(path)) {
    failed_.insert(source);
    LogApp("书签图标读取失败: " + path.toStdString());
    return QPixmap();
  }
  pixmap = TrimTransparentPadding(pixmap);
  images_[source] = pixmap;
  return pixmap;
}

void BookmarkIconCache::RequestRemote(const std::string& url) {
  if (network_ == nullptr || pending_.count(url) != 0) {
    return;
  }
  pending_.insert(url);
  QNetworkRequest request(QUrl(QString::fromStdString(url)));
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  network_->get(request);
}

void BookmarkIconCache::Paint(QPainter* painter, const QRectF& rect,
                              const Bookmark& bookmark, bool dark) {
  if (painter == nullptr || rect.width() <= 0 || rect.height() <= 0) {
    return;
  }
  // 优先级与旧版 BookmarkVisuals.Create 完全一致：
  // IconText > IconSource > 文件夹 > 首字。
  const std::string icon_text = NormalizeIconText(bookmark.icon_text);
  if (!icon_text.empty()) {
    PaintTextIcon(painter, rect, QString::fromStdString(icon_text),
                  bookmark.icon_color, dark);
    return;
  }
  if (!bookmark.icon_source.empty()) {
    const QPixmap pixmap = SourcePixmap(bookmark.icon_source);
    if (!pixmap.isNull()) {
      const QRectF box = SquareIn(rect);
      const QTransform transform = painter->deviceTransform();
      const QRectF device_box = transform.mapRect(box);
      const QSizeF fitted = QSizeF(pixmap.size()).scaled(
          device_box.size(), Qt::KeepAspectRatio);
      const QSize size(std::max(1, qRound(fitted.width())),
                       std::max(1, qRound(fitted.height())));
      const QString key = QStringLiteral("grancypher.bookmark.%1.%2x%3")
                              .arg(pixmap.cacheKey())
                              .arg(size.width())
                              .arg(size.height());
      QPixmap scaled;
      if (!QPixmapCache::find(key, &scaled)) {
        scaled = pixmap.scaled(size, Qt::IgnoreAspectRatio,
                               Qt::SmoothTransformation);
        QPixmapCache::insert(key, scaled);
      }
      const QPointF center = device_box.center();
      const QRectF device_target(qRound(center.x() - size.width() / 2.0),
                                 qRound(center.y() - size.height() / 2.0),
                                 size.width(), size.height());
      const QRectF target = transform.inverted().mapRect(device_target);
      painter->save();
      painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
      painter->drawPixmap(target, scaled, QRectF(scaled.rect()));
      painter->restore();
      return;
    }
    // 远程图还在路上（或已失败）——先画兜底图标，下载完会通知重画。
  }
  if (bookmark.is_folder) {
    PaintFolderIcon(painter, rect, bookmark.icon_color, dark);
    return;
  }
  PaintInitialsIcon(painter, rect,
                    QString::fromStdString(BookmarkInitials(bookmark.title)),
                    bookmark.icon_color, dark);
}

}  // namespace grancypher
