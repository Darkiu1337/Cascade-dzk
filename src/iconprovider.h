#pragma once

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>
#include <QString>

// Thread-safe cached SVG icon provider serving crisp stroke icons
// at image://icon/<name>/<px>/<rrggbb> without per-hover QML Shape/SVG overhead.
class IconImageProvider : public QQuickImageProvider {
public:
    IconImageProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    mutable QMutex m_mutex;
    QCache<QString, QImage> m_cache; // cost in KB
};
