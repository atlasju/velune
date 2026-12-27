#pragma once

#include <QStringList>
#include <QVariantList>

namespace TrackPolicy {

// Find readable sidecars beside an absolute local media path, strongest match first.
QStringList externalFiles(const QString &localMediaPath, const QString &language);

// Normalize provider language labels with the same aliases used for local tracks.
QStringList languageCodes(const QString &labels);

// Representative letters for a track before any decoded dialogue is available.
QString subtitleSample(const QVariantMap &track, const QString &preferred);

// Return an mpv track ID for an explicit preference, or -1 to leave selection on auto.
int choose(const QVariantList &tracks, const QString &type, const QString &language);

}
