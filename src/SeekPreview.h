#pragma once

#include <QCache>
#include <QFutureWatcher>
#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QUrl>

#include <memory>

struct SeekPreviewRequest;

class SeekPreview : public QQuickPaintedItem
{
    Q_OBJECT
public:
    explicit SeekPreview(QQuickItem *parent = nullptr);
    ~SeekPreview() override;

    Q_INVOKABLE void request(const QString &file, int second);
    void paint(QPainter *painter) override;

private:
    void decode();
    void finishDecode();

    QTimer m_delay;
    QTimer m_timeout;
    QFutureWatcher<QImage> m_decoder;
    std::shared_ptr<SeekPreviewRequest> m_active;
    // Only the most recent media is retained. At 352×192 RGB this stays below 10 MiB.
    QCache<int, QImage> m_cache{48};
    QUrl m_cachedSource;
    QImage m_frame;
    QUrl m_source;
    int m_position = -1;
    quint64 m_generation = 0;
};
