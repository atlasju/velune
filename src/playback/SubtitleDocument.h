#pragma once

#include <QByteArray>
#include <QString>

namespace SubtitleDocument {

struct Result {
    QByteArray utf8;
    QString extension;
    int cues = 0;
    double lastEnd = 0;
    QString language;
    // A substantial Chinese + English sample, with a clear script majority.
    QString bilingualChinese;
};

// An empty result indicates invalid or unsupported input. Duration and lastEnd are in seconds.
Result inspect(const QByteArray &data, double duration, int delayMs = 0);

}
