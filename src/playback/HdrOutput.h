#pragma once

#include <QObject>
#include <QTimer>

struct mpv_handle;

class HdrOutput : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool embeddedActive READ embeddedActive NOTIFY changed)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool experimentalVulkan READ experimentalVulkan CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QString transfer READ transfer NOTIFY changed)
public:
    explicit HdrOutput(QObject *parent = nullptr);
    ~HdrOutput() override;
    bool available() const;
    bool playing() const { return started && !paused; }
    bool embeddedActive() const { return embeddedHdr; }
    void setEmbeddedActive(bool active) {
        if (embeddedHdr != active) {
            embeddedHdr = active;
            emit changed();
        }
    }
    bool experimentalVulkan() const;
    bool active() const { return output != nullptr; }
    QString transfer() const { return target; }
    void attach(mpv_handle *player) { embedded = player; }
    void reset();
    void syncTracks();
    Q_INVOKABLE void open();
    Q_INVOKABLE void close();
signals:
    void changed();
    void message(const QString &text);
private:
    void poll();
    void finish(bool failed);
    QTimer timer;
    mpv_handle *embedded = nullptr;
    mpv_handle *output = nullptr;
    QString target;
    QByteArray audioSelection;
    QByteArray subtitleSelection;
    double position = 0;
    bool embeddedPaused = false;
    bool paused = false;
    bool embeddedHdr = false;
    bool started = false;
};
