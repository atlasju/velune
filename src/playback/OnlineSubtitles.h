#pragma once

#include "SubtitleMatch.h"

#include <QObject>
#include <QSet>
#include <QVariantList>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

class OnlineSubtitles final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool automatic READ automatic WRITE setAutomatic NOTIFY automaticChanged)
    Q_PROPERTY(bool available READ available NOTIFY mediaChanged)
    Q_PROPERTY(QString query READ query NOTIFY mediaChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)

public:
    explicit OnlineSubtitles(QNetworkAccessManager *network = nullptr);
    ~OnlineSubtitles() override;

    bool automatic() const { return m_automatic; }
    bool available() const { return !m_media.path.isEmpty(); }
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    QString query() const;
    QVariantList results() const;

    void setAutomatic(bool enabled);
    void setMedia(const SubtitleMatch::Media &media, bool allowAutomatic);
    void selectionChanged();
    bool active(quint64 ticket) const { return m_busy && ticket == m_ticket; }
    void loaded(quint64 ticket, bool success);
    Q_INVOKABLE void search(const QString &keywords);
    Q_INVOKABLE void choose(int index);
    Q_INVOKABLE void cancel();

signals:
    void automaticChanged();
    void mediaChanged();
    void stateChanged();
    void resultsChanged();
    void loadRequested(const QString &path, const QString &language, quint64 ticket);

private:
    void stop();
    void setState(const QString &message, bool busy = false);
    void start(bool automatic, const QString &keywords = {});
    void lookup(SubtitleMatch::Source source, const QByteArray &key);
    void finishLookup();
    void tryNext();
    void download(int index);
    void request(const QUrl &url, const QByteArray &body, int limit, std::function<void(QByteArray)> done);
    void stage(const QString &file, const QString &language);
    void failed();

    QNetworkAccessManager *m_network;
    QList<QNetworkReply *> m_replies;
    SubtitleMatch::Media m_media;
    SubtitleMatch::Fingerprint m_id;
    QList<SubtitleMatch::Candidate> m_candidates;
    QUrl m_current;
    QString m_status;
    QString m_staged;
    bool m_automatic = false;
    bool m_allowAutomatic = false;
    bool m_busy = false;
    bool m_autoRun = false;
    int m_pending = 0;
    int m_successes = 0;
    int m_index = -1;
    QSet<QUrl> m_attempted;
    quint64 m_ticket = 0;
};
