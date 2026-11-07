#include <GranCypherUI/GranCypherUI.h>
#include <QDir>
#include <QImage>
#include <iostream>
using namespace GranCypher;
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    int failures = 0;
    auto check = [&](bool ok, const QString &msg) {
        if (!ok) {
            std::cerr << msg.toStdString() << '\n';
            failures++;
        }
    };
    auto files = QDir(":/grancypher/layers").entryList({"*_fill.png"}, QDir::Files);
    check(files.size() == 29, "expected 29 layered skins");
    for (auto file : files) {
        const QString name = file.left(file.size() - 9);
        QImage composite(":/grancypher/" + name + ".png");
        check(!composite.isNull(), name + ": missing composite");
        if (composite.isNull())
            continue;
        int clear = 0, partial = 0, opaque = 0;
        for (int y = 0; y < composite.height(); y++)
            for (int x = 0; x < composite.width(); x++) {
                int a = composite.pixelColor(x, y).alpha();
                clear += a == 0;
                partial += a > 0 && a < 255;
                opaque += a == 255;
            }
        check(clear > 0 && partial > 0 && opaque > 0, name + ": invalid alpha coverage");
        QImage live(composite.size(), QImage::Format_ARGB32_Premultiplied);
        live.fill(Qt::transparent);
        {
            QPainter p(&live);
            drawSkin(p, live.rect(), name);
        }
        QImage expected = composite.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        int maxError = 0;
        for (int y = 0; y < live.height(); y++)
            for (int x = 0; x < live.width(); x++) {
                QRgb a = live.pixel(x, y), b = expected.pixel(x, y);
                for (int shift : {0, 8, 16, 24})
                    maxError = std::max(
                        maxError, std::abs(int((a >> shift) & 255) - int((b >> shift) & 255)));
            }
        check(maxError <= 3, name + ": layer composition mismatch " + QString::number(maxError));
        // Integer DPI must use the matching source density without losing nine-slice caps.
        for (int density : {2, 3}) {
            QImage highExpected(":/grancypher/" + name + QString("@%1x.png").arg(density));
            check(highExpected.size() == composite.size() * density,
                  name + ": missing high DPI image");
            QImage high(composite.size() * density, QImage::Format_ARGB32_Premultiplied);
            high.setDevicePixelRatio(density);
            high.fill(Qt::transparent);
            {
                QPainter p(&high);
                drawSkin(p, QRect(QPoint(), composite.size()), name);
            }
            highExpected = highExpected.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            int error = 0;
            for (int y = 0; y < high.height(); y++)
                for (int x = 0; x < high.width(); x++) {
                    QRgb a = high.pixel(x, y), b = highExpected.pixel(x, y);
                    for (int shift : {0, 8, 16, 24})
                        error = std::max(
                            error, std::abs(int((a >> shift) & 255) - int((b >> shift) & 255)));
                }
            check(error <= 3, name + ": high DPI composition mismatch " + QString::number(density) +
                                  "x: " + QString::number(error));
        }
        for (auto layer : {SkinLayer::Fill, SkinLayer::Border, SkinLayer::Shadow}) {
            QImage im(composite.size(), QImage::Format_ARGB32_Premultiplied);
            im.fill(Qt::transparent);
            {
                QPainter p(&im);
                drawSkinLayer(p, im.rect(), name, layer);
            }
            if (layer == SkinLayer::Border)
                check(im.pixelColor(im.width() / 2, im.height() / 2).alpha() == 0,
                      name + ": border contains center matte");
            if (layer == SkinLayer::Fill)
                check(im.pixelColor(im.width() / 2, im.height() / 2).alpha() == 255,
                      name + ": fill center lost opacity");
            if (layer == SkinLayer::Shadow) {
                int maxA = 0;
                for (int y = 0; y < im.height(); y++)
                    for (int x = 0; x < im.width(); x++)
                        maxA = std::max(maxA, im.pixelColor(x, y).alpha());
                check(maxA > 0 && maxA < 100, name + ": shadow not partially transparent");
            }
        }
    }
    for (auto name : {"social_normal", "social_hover", "social_pressed", "social_disabled"}) {
        QImage im(QString(":/grancypher/") + name + ".png");
        int transparent = 0;
        for (int y = 0; y < im.height(); y++)
            for (int x = 0; x < im.width(); x++)
                transparent += im.pixelColor(x, y).alpha() == 0;
        check(transparent > im.width() * im.height() / 4, QString(name) + ": matte not removed");
    }
    std::cout << (failures ? "FAIL" : "PASS")
              << ": 29 RGBA skins / 87 layers / native composition / 4 icons\n";
    return failures ? 1 : 0;
}
