#pragma once

#include <QHash>
#include <QObject>
#include <QVariantMap>

struct mpv_handle;

class ExtraControls : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double loopA READ loopA NOTIFY loopChanged)
    Q_PROPERTY(double loopB READ loopB NOTIFY loopChanged)

public:
    explicit ExtraControls(QObject *parent = nullptr);

    void attach(mpv_handle *handle);
    void reset();
    bool handleReply(quint64 request, int error);

    double loopA() const { return m_loopA; }
    double loopB() const { return m_loopB; }

    Q_INVOKABLE void toggleAB(double position);
    Q_INVOKABLE void clearAB();
    Q_INVOKABLE void screenshot();
    Q_INVOKABLE void stepFrame(bool backwards);
    Q_INVOKABLE QVariantMap info() const;

signals:
    void loopChanged();
    void message(const QString &text);

private:
    int clearLoop();
    bool hasVideo() const;

    mpv_handle *m_handle = nullptr;
    QHash<quint64, QString> m_pendingScreenshots;
    quint64 m_nextScreenshot = 0;
    double m_loopA = -1;
    double m_loopB = -1;
};
