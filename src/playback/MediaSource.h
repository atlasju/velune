#pragma once

#include <QUrl>

class MediaSource
{
public:
  static QUrl fromInput(const QString &input);
  static bool isAbsoluteLocalPath(const QString &path);
  static QByteArray mpvFilename(const QString &path);
  static QUrl normalizeSmbUrl(QUrl url);
  // Returns a Qt-friendly UNC path or an empty string when the URL cannot map to one.
  static QString windowsUncPath(const QUrl &url);
  // SMB resolution can wait for the platform's file service. Call it on a worker thread.
  static QUrl resolve(const QUrl &url);
};
