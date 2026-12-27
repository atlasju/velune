#pragma once
#include <QtGlobal>

#ifdef Q_OS_LINUX
#include "platform/linux/PlaybackInhibitor.h"
#endif
#include "ExtraControls.h"
#include "OnlineSubtitles.h"
#include "HdrOutput.h"

#include <QByteArray>
#include <QMap>
#include <QQueue>
#include <QSet>
#include <QQuickItem>
#include "Preferences.h"
#include <QStringList>
#include <QUrl>
#include <QVariant>

#include <initializer_list>
#include <memory>

class VideoItem : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(ExtraControls *extras READ extras CONSTANT)
    Q_PROPERTY(OnlineSubtitles *onlineSubtitles READ onlineSubtitles CONSTANT)
    Q_PROPERTY(HdrOutput *hdrOutput READ hdrOutput CONSTANT)
    Q_PROPERTY(bool idle READ idle NOTIFY idleChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(double bufferedUntil READ bufferedUntil NOTIFY bufferChanged)
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList playlist READ playlist NOTIFY playlistChanged)
    Q_PROPERTY(int playlistIndex READ playlistIndex NOTIFY playlistIndexChanged)
    Q_PROPERTY(QString loopMode READ loopMode NOTIFY loopModeChanged)
    Q_PROPERTY(bool shuffled READ shuffled NOTIFY shuffledChanged)
    Q_PROPERTY(QVariantList chapters READ chapters NOTIFY chaptersChanged)
    Q_PROPERTY(QString preferredAudioLanguage READ preferredAudioLanguage WRITE setPreferredAudioLanguage NOTIFY preferredAudioLanguageChanged)
    Q_PROPERTY(QString preferredSubtitleLanguage READ preferredSubtitleLanguage WRITE setPreferredSubtitleLanguage NOTIFY preferredSubtitleLanguageChanged)

public:
    explicit VideoItem(QQuickItem *parent = nullptr);
    ~VideoItem() override;

    ExtraControls *extras() { return &m_extras; }
    OnlineSubtitles *onlineSubtitles() { return &m_online; }
    HdrOutput *hdrOutput() { return &m_hdrOutput; }
    bool idle() const { return m_idle; }
    bool loaded() const { return m_loaded; }
    bool paused() const { return m_paused; }
    double bufferedUntil() const { return m_bufferedUntil; }
    bool buffering() const { return m_buffering; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    double volume() const { return m_volume; }
    QString title() const { return m_title; }
    QString errorMessage() const { return m_errorMessage; }
    QVariantMap settings() const { return m_settings; }
    QVariantList playlist() const { return m_playlist; }
    int playlistIndex() const { return m_playlistIndex; }
    QString loopMode() const { return m_loopMode; }
    bool shuffled() const { return m_shuffled; }
    QVariantList chapters() const { return m_chapters; }
    QString preferredAudioLanguage() const { return m_preferredAudioLanguage; }
    QString preferredSubtitleLanguage() const { return m_preferredSubtitleLanguage; }
    Q_INVOKABLE void setPreferredAudioLanguage(const QString &language);
    Q_INVOKABLE void setPreferredSubtitleLanguage(const QString &language);

    Q_INVOKABLE void open(const QUrl &url);
    Q_INVOKABLE void openFiles(const QStringList &sources, bool append);
    Q_INVOKABLE bool openUrls(QList<QUrl> urls, bool append);
    Q_INVOKABLE bool openKdeUrls(const QByteArray &uriList, bool append);
    Q_INVOKABLE void playIndex(int index);
    Q_INVOKABLE void previousItem();
    Q_INVOKABLE void nextItem();
    Q_INVOKABLE void playNext(int index);
    Q_INVOKABLE void removeItem(int index);
    Q_INVOKABLE void moveItem(int from, int to);
    Q_INVOKABLE void clearPlaylist();
    Q_INVOKABLE bool savePlaylist(const QUrl &destination) const;
    Q_INVOKABLE QStringList subtitleFonts() const;
    Q_INVOKABLE QString subtitlePreview() const;
    Q_INVOKABLE void setAssStyle(const QString &mode);
    Q_INVOKABLE void seekSubtitle(bool backwards);
    Q_INVOKABLE void setLoopMode(const QString &mode);
    Q_INVOKABLE void toggleShuffle();
    Q_INVOKABLE void sortPlaylist(bool descending);
    Q_INVOKABLE void playChapter(int index);
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void seek(double absoluteSeconds);
    Q_INVOKABLE void setVolume(double volume);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void setOption(const QString &name, const QVariant &value);
    Q_INVOKABLE void setFitMode(const QString &mode);
    Q_INVOKABLE void setCrop(const QString &crop);
    Q_INVOKABLE void setAudioEq(const QVariantList &gains);
    Q_INVOKABLE void addTrack(const QUrl &url, const QString &type);

signals:
    void idleChanged();
    void loadedChanged();
    void pausedChanged();
    void bufferChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void titleChanged();
    void errorMessageChanged();
    void settingsChanged();
    void playlistChanged();
    void playlistIndexChanged();
    void loopModeChanged();
    void shuffledChanged();
    void chaptersChanged();
    void preferredAudioLanguageChanged();
    void preferredSubtitleLanguageChanged();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    struct Playback;
    struct OpenRequest {
        QList<QUrl> sources;
        bool append;
        QList<QUrl> resolved;
    };

    void createVideoSurface();
    void processEvents();
    void rendererInitialized(int result, bool vulkan);
    void enqueueSources(QList<QUrl> sources, bool append);
    void openPendingSources();
    void loadSources(const OpenRequest &request, const QList<QUrl> &resolved);
    void cancelPendingSources();
    void stopPlayback(bool keepPlaylist);
    bool playlistCommand(std::initializer_list<const char *> arguments);
    bool movePlaylistEntry(int from, int to);
    void refreshPlaylist();
    void refreshChapters();
    void addTrackSource(const QUrl &url, bool audio, bool usesSmb = false);
    bool trackFileIsCurrent() const;
    void selectPreferredTrack(bool audio, bool restoreAuto = false);
    void discoverSubtitles();
    void loadDiscoveredSubtitles(const QStringList &sources);
    void prepareOnlineSubtitles(const QString &path);
    void loadOnlineSubtitle(const QString &path, const QString &language, quint64 ticket);
    bool selectOnlineSubtitle(const QString &path);
    void updateIdle();
    void resetMedia();
    void setErrorMessage(const QString &error);
    void setSettingValue(const QString &name, const QVariant &value);
    void writeMpvOption(const char *name, const QByteArray &value, quint64 request = 0);
    void applyCrop(const QString &label, const QByteArray &geometry);
    void updateFitMode();
    void updateVideoStatus();
    void settingCommandReply(quint64 request, int result);

    template<typename T>
    void updateProperty(T &property, T value, void (VideoItem::*notify)());

#ifdef Q_OS_LINUX
    Velune::Desktop::PlaybackInhibitor m_inhibitor;
#endif
    std::shared_ptr<Playback> m_playback;
    QQuickItem *m_surface = nullptr;
    ExtraControls m_extras;
    OnlineSubtitles m_online;
    QString m_pendingSubtitlePath;
    QSet<QString> m_onlineTracks;
    HdrOutput m_hdrOutput;
    QQueue<OpenRequest> m_pendingOpens;
    QString m_backendError;
    QString m_title;
    QString m_errorMessage;
    QVariantMap m_settings;
    Preferences m_preferences;
    QString m_preferredAudioLanguage;
    QString m_preferredSubtitleLanguage;
    QSet<uint> m_subtitleLetters[2];
    QString m_subtitlePreview[2];
    QStringList m_rankedSidecars;
    QMap<quint64, QString> m_sidecarRequests;
    quint64 m_subtitleScan = 0;
    quint64 m_audioSelectionRevision = 0;
    quint64 m_subtitleSelectionRevision = 0;
    qint64 m_playingEntryId = -1;
    bool m_manualAudio = false;
    bool m_manualSubtitle = false;
    QVariantList m_playlist;
    QVariantList m_chapters;
    QMap<qint64, QUrl> m_smbSources;
    QString m_loopMode = QStringLiteral("off");
    int m_playlistIndex = -1;
    bool m_shuffled = false;
    QMap<quint64, QString> m_cropCommands;
    QMap<quint64, QVariantList> m_equalizerCommands;
    QMap<quint64, QPair<size_t, QString>> m_preferenceCommands;
    quint64 m_nextSettingRequest = 0;
    quint64 m_sourceRequest = 0;
    quint64 m_fileGeneration = 0;
    bool m_resolvingSource = false;
    bool m_keepAspect = true;
    double m_panScan = 0;
    bool m_idle = true;
    bool m_mpvIdle = true;
    bool m_waitingForFile = false;
    bool m_fileActive = false;
    bool m_activeSourceUsesSmb = false;
    bool m_loaded = false;
    bool m_paused = false;
    double m_bufferedUntil = 0;
    bool m_buffering = false;
    double m_position = 0;
    double m_duration = 0;
    double m_volume = 100;
};
