#pragma once

#include <QByteArray>
#include <QList>
#include <QStringList>
#include <QUrl>

namespace SubtitleMatch {

struct Fingerprint {
    QByteArray cid;
    QByteArray shooter;
    QByteArray cacheKey;
};

struct Media {
    QString path;
    QString language;
    double duration = 0;
    double fps = 0;
};

enum class Source { Shooter, Thunder, Title };
struct Candidate {
    Source source;
    QUrl url;
    QString title;
    QString format;
    QStringList languages;
    double end = 0;
    int delayMs = 0;
    int rank = 0;
    bool automatic = false;
};

Fingerprint fingerprint(const QString &path);
QString query(const QString &stem);
bool parse(Source source, const QByteArray &response, const Media &media, QList<Candidate> &matches);
void rank(QList<Candidate> &matches);
bool safeUrl(const QUrl &url);

}
