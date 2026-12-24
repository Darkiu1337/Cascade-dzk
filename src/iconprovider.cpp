#include "iconprovider.h"

#include <QHash>
#include <QPainter>
#include <QSvgRenderer>
#include <algorithm>

namespace {

const QHash<QString, QByteArray> &iconPaths() {
    static const QHash<QString, QByteArray> paths{
        {"plus", "M12 5v14M5 12h14"},
        {"minus", "M5 12h14"},
        {"search", "M10.5 3.5a7 7 0 1 0 0 14 7 7 0 0 0 0-14zM15.6 15.6L21 21"},
        {"sliders", "M4 7h16M4 12h16M4 17h16M8 4v6M16 9v6M11 14v6"},
        {"help", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM9.6 9.4a2.5 2.5 0 1 1 3.6 2.3c-.8.4-1.2 1-1.2 1.9M12 17h.01"},
        {"pause", "M9 5v14M15 5v14"},
        {"play", "M8 5.5l11 6.5-11 6.5z"},
        {"close", "M6 6l12 12M18 6L6 18"},
        {"folder", "M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"},
        {"trash", "M4 7h16M9 7V4.5h6V7M6.5 7l1 13h9l1-13M10 11v5.5M14 11v5.5"},
        {"copy", "M9 9h10.5v12H9zM5 15.5V3h10.5"},
        {"link", "M10 13.5a4 4 0 0 0 5.7 0l2.1-2.1a4 4 0 0 0-5.7-5.7l-1 1M14 10.5a4 4 0 0 0-5.7 0l-2.1 2.1a4 4 0 0 0 5.7 5.7l1-1"},
        {"chevron", "M8 10l4 4 4-4"},
        {"chevron-down", "M8 10l4 4 4-4"},
        {"chevron-up", "M8 14l4-4 4 4"},
        {"download", "M12 3v12M7 10l5 5 5-5M4 20h16"},
        {"video", "M3 6h13v12H3zM16 10l5-3v10l-5-3"},
        {"audio", "M9 18V5l10-2v13M9 18a2.5 2.5 0 1 1-5 0 2.5 2.5 0 0 1 5 0zM19 16a2.5 2.5 0 1 1-5 0 2.5 2.5 0 0 1 5 0z"},
        {"archive", "M4 4h16v5H4zM5.5 9v11h13V9M10 13h4"},
        {"image", "M3 5h18v14H3zM3 15l5-5 4 4 3-3 6 6M15.5 8.5h.01"},
        {"doc", "M6 3h8l4 4v14H6zM14 3v4h4M9 12h6M9 16h6"},
        {"file", "M6 3h8l4 4v14H6zM14 3v4h4"},
        {"app", "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z"},
        {"globe", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM3 12h18M12 3c3.2 3.5 3.2 14.5 0 18M12 3c-3.2 3.5-3.2 14.5 0 18"},
        {"check", "M5 13l4 4L19 7"},
        {"alert", "M12 4l9 16H3zM12 10v4M12 17h.01"},
        {"clipboard", "M9 4.5h6v3H9zM7 5.5H5v15.5h14V5.5h-2M9 11h6M9 15h6"},
        {"filter", "M3 5h18l-7 8v6l-4 2v-8z"},
        {"refresh", "M4 12a8 8 0 1 0 2.3-5.6M4 4v4h4"},
        {"external", "M14 4h6v6M20 4l-9 9M18 14v5H5V5h5"},
        {"list", "M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01"},
        {"stop", "M7 7h10v10H7z"},
        {"magnet", "M5 3v8a7 7 0 0 0 14 0V3M5 3h4v8a3 3 0 0 0 6 0V3h4M4 3h6M14 3h6M5 7h4M15 7h4"},
    };
    return paths;
}

} // namespace

IconImageProvider::IconImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image) {
    m_cache.setMaxCost(1024); // ~1 MB of rendered crisp icons
}

QImage IconImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    // Format: <name>/<px>/<rrggbb>
    const QStringList parts = id.split('/');
    if (parts.isEmpty())
        return {};
    const QString name = parts[0];
    int px = (parts.size() >= 2) ? parts[1].toInt() : 28;
    if (px <= 0)
        px = requestedSize.isValid() ? std::max(requestedSize.width(), requestedSize.height()) : 28;
    px = std::clamp(px, 12, 128);
    const QString color = (parts.size() >= 3 && parts[2].size() == 6) ? parts[2].toLower() : QStringLiteral("e4e4e7");

    const QString key = QStringLiteral("%1/%2/%3").arg(name).arg(px).arg(color);
    {
        QMutexLocker lock(&m_mutex);
        if (const QImage *hit = m_cache.object(key)) {
            if (size)
                *size = hit->size();
            return *hit;
        }
    }

    QByteArray pathData = iconPaths().value(name);
    if (pathData.isEmpty())
        pathData = iconPaths().value(QStringLiteral("download"));

    QByteArray svg;
    svg.reserve(240 + pathData.size());
    svg += "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' width='24' height='24' "
           "fill='none' stroke='#";
    svg += color.toLatin1();
    svg += "' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'><path d='";
    svg += pathData;
    svg += "'/></svg>";

    QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QSvgRenderer renderer(svg);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&painter, QRectF(0, 0, px, px));
    painter.end();

    if (size)
        *size = img.size();
    const int costKb = std::max(1, static_cast<int>(img.sizeInBytes() / 1024));
    {
        QMutexLocker lock(&m_mutex);
        m_cache.insert(key, new QImage(img), costKb);
    }
    return img;
}
