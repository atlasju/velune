#include "MediaSource.h"
#include "platform/MediaIO.h"

#include <QStringDecoder>

#include <algorithm>

QUrl MediaSource::fromInput(const QString &input)
{
  if (input.startsWith(QStringLiteral("smb://"), Qt::CaseInsensitive)) {
    return normalizeSmbUrl(QUrl(input));
  }
  return MediaIO::localOrOtherUrlFromInput(input);
}

bool MediaSource::isAbsoluteLocalPath(const QString &path)
{
  return MediaIO::isAbsoluteLocalPath(path);
}

QByteArray MediaSource::mpvFilename(const QString &path)
{
  return MediaIO::mpvFilename(path);
}

QUrl MediaSource::normalizeSmbUrl(QUrl url)
{
  if (url.isValid() && url.scheme() == QStringLiteral("smb")) {
    // These characters can remain literal in QUrl's encoded path. Escape them
    // only in the path to keep IPv6 brackets and existing escapes intact.
    QString path = url.path(QUrl::FullyEncoded);
    path.replace(u'+', QStringLiteral("%2B"));
    path.replace(u'[', QStringLiteral("%5B"));
    path.replace(u']', QStringLiteral("%5D"));
    url.setPath(path, QUrl::StrictMode);
  }
  return url;
}

QString MediaSource::windowsUncPath(const QUrl &url)
{
  if (!url.isValid() || url.scheme() != QStringLiteral("smb") || !url.userInfo().isNull()
      || url.hasQuery() || url.hasFragment() || (url.port() != -1 && url.port() != 445)) {
    return {};
  }

  QString host = url.host(QUrl::EncodeUnicode);
  if (host.isEmpty()) {
    return {};
  }
  if (url.authority().startsWith(u'[')) {
    // Windows uses the ipv6-literal.net suffix for IPv6 addresses in UNC paths.
    if (!host.contains(u':') || host.contains(u'%')) {
      return {};
    }
    host.replace(u':', u'-');
    host += QStringLiteral(".ipv6-literal.net");
  }

  const QString path = url.path(QUrl::FullyEncoded);
  if (!path.startsWith(u'/') || path.size() < 2 || path.at(1) == u'/') {
    return {};
  }

  // Split before decoding so an encoded slash cannot become a path separator.
  const auto components = QStringView(path).sliced(1).split(u'/');
  QString unc = QStringLiteral("//") + host;
  QStringDecoder decoder(QStringDecoder::Utf8,
    QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
  for (qsizetype i = 0; i < components.size(); ++i) {
    const auto &component = components.at(i);
    if (component.isEmpty() && i != components.size() - 1) {
      return {};
    }
    const QString name = decoder(QByteArray::fromPercentEncoding(component.toLatin1()));
    const QStringView invalidCharacters(u"<>:\"/\\|?*");
    if (decoder.hasError() || name.endsWith(u'.') || name.endsWith(u' ')
        || std::any_of(name.cbegin(), name.cend(), [&](QChar character) {
          return character.unicode() < 32 || invalidCharacters.contains(character);
        })) {
      return {};
    }
    unc += u'/' + name;
  }
  return unc;
}

QUrl MediaSource::resolve(const QUrl &url)
{
  return url.isValid() && url.scheme() == QStringLiteral("smb") ? MediaIO::resolveSmb(url) : url;
}
