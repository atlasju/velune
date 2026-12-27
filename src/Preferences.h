#pragma once

#include <QSettings>

// Qt Quick Settings needs a real file URL. Preserve the existing Linux .conf
// location and avoid passing a Windows registry key as a local filename.
class Preferences final : public QSettings
{
public:
#ifdef Q_OS_WIN
    static constexpr Format storageFormat = IniFormat;
#else
    static constexpr Format storageFormat = NativeFormat;
#endif
    Preferences()
        : QSettings(storageFormat, UserScope, QStringLiteral("Velune"), QStringLiteral("velune"))
    {
    }
};
