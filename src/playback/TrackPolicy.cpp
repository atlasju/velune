#include "TrackPolicy.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <optional>
#include <tuple>

using namespace Qt::StringLiterals;

namespace {

struct Language {
    QLocale::Language code = QLocale::AnyLanguage;
    QLocale::Script script = QLocale::AnyScript;
    QLocale::Territory territory = QLocale::AnyTerritory;

    bool operator==(const Language &) const = default;
};

QString normalized(const QString &text)
{
    return text.normalized(QString::NormalizationForm_KC).toCaseFolded().trimmed();
}

const QHash<QString, QList<Language>> &languageNames()
{
    static const Language chinese{QLocale::Chinese};
    static const Language hans{QLocale::Chinese, QLocale::SimplifiedChineseScript};
    static const Language hant{QLocale::Chinese, QLocale::TraditionalChineseScript};
    static const Language cantonese{QLocale::Cantonese};
    static const Language english{QLocale::English};
    static const Language japanese{QLocale::Japanese};
    static const Language korean{QLocale::Korean};

    static const QHash<QString, QList<Language>> names = {
        {u"mandarin"_s, {chinese}}, {u"cmn"_s, {chinese}}, {u"普通话"_s, {chinese}},
        {u"普通話"_s, {chinese}}, {u"国语"_s, {chinese}}, {u"國語"_s, {chinese}},
        {u"中文"_s, {chinese}}, {u"中"_s, {chinese}},
        {u"chs"_s, {hans}}, {u"zhs"_s, {hans}}, {u"sc"_s, {hans}}, {u"gb"_s, {hans}},
        {u"gbk"_s, {hans}}, {u"gb2312"_s, {hans}}, {u"zhcn"_s, {hans}}, {u"cn"_s, {hans}},
        {u"simplified chinese"_s, {hans}}, {u"chinese simplified"_s, {hans}},
        {u"simplified"_s, {hans}}, {u"简体中文"_s, {hans}}, {u"簡體中文"_s, {hans}},
        {u"简体"_s, {hans}}, {u"簡體"_s, {hans}}, {u"简中"_s, {hans}},
        {u"簡中"_s, {hans}}, {u"简"_s, {hans}}, {u"簡"_s, {hans}},
        {u"cht"_s, {hant}}, {u"zht"_s, {hant}}, {u"tc"_s, {hant}}, {u"big5"_s, {hant}},
        {u"zhtw"_s, {hant}}, {u"zhhk"_s, {hant}}, {u"zhmo"_s, {hant}}, {u"tw"_s, {hant}}, {u"hk"_s, {hant}},
        {u"traditional chinese"_s, {hant}}, {u"chinese traditional"_s, {hant}},
        {u"traditional"_s, {hant}}, {u"繁體中文"_s, {hant}}, {u"繁体中文"_s, {hant}},
        {u"繁體"_s, {hant}}, {u"繁体"_s, {hant}}, {u"繁中"_s, {hant}}, {u"繁"_s, {hant}},
        {u"粤语"_s, {cantonese}}, {u"粵語"_s, {cantonese}}, {u"粤"_s, {cantonese}},
        {u"粵"_s, {cantonese}}, {u"廣東話"_s, {cantonese}}, {u"广东话"_s, {cantonese}},
        {u"英文"_s, {english}}, {u"英语"_s, {english}}, {u"英語"_s, {english}}, {u"英"_s, {english}},
        {u"日文"_s, {japanese}}, {u"日语"_s, {japanese}}, {u"日語"_s, {japanese}},
        {u"日本語"_s, {japanese}}, {u"jp"_s, {japanese}}, {u"韩文"_s, {korean}},
        {u"韩语"_s, {korean}}, {u"韓語"_s, {korean}}, {u"한국어"_s, {korean}}, {u"kr"_s, {korean}},
        {u"简英"_s, {hans, english}}, {u"簡英"_s, {hans, english}}, {u"繁英"_s, {hant, english}},
        {u"简英双语"_s, {hans, english}}, {u"簡英雙語"_s, {hans, english}},
        {u"繁英双语"_s, {hant, english}}, {u"繁英雙語"_s, {hant, english}},
        {u"简繁"_s, {hans, hant}}, {u"簡繁"_s, {hans, hant}},
        {u"简繁双语"_s, {hans, hant}}, {u"簡繁雙語"_s, {hans, hant}}
    };
    return names;
}

const QHash<QString, Language> &localeNames()
{
    static const auto names = [] {
        QHash<QString, Language> result;
        const auto languages = QLocale::matchingLocales(QLocale::AnyLanguage, QLocale::AnyScript, QLocale::AnyTerritory);
        for (const QLocale &locale : languages) {
            const auto code = locale.language();
            if (code == QLocale::C) {
                continue;
            }
            const Language language{code};
            const QString name = normalized(QLocale::languageToString(code));
            if (!result.contains(name)) {
                result.insert(name, language);
            }
            const QString endonym = normalized(locale.nativeLanguageName());
            if (!endonym.isEmpty() && !result.contains(endonym)) {
                result.insert(endonym, language);
            }
        }
        return result;
    }();
    return names;
}

Language languageCode(QString code)
{
    static const QRegularExpression format(u"^[a-z]{2,3}(?:-[a-z0-9]{2,8})*$"_s);
    code.replace(u'_', u'-');
    if (!format.match(code).hasMatch()) {
        return {};
    }
    const QStringList parts = code.split(u'-');
    Language language{parts.front() == u"cmn" ? QLocale::Chinese : QLocale::codeToLanguage(parts.front())};
    if (language.code == QLocale::C || language.code == QLocale::AnyLanguage) {
        return {};
    }
    for (qsizetype i = 1; i < parts.size(); ++i) {
        const QString &part = parts[i];
        if (part.size() == 4 && !part.front().isDigit() && language.script == QLocale::AnyScript) {
            language.script = QLocale::codeToScript(part);
            if (language.script == QLocale::AnyScript) {
                return {};
            }
        } else if ((part.size() == 2 || (part.size() == 3 && part.front().isDigit()))
                   && language.territory == QLocale::AnyTerritory) {
            language.territory = QLocale::codeToTerritory(part);
            if (language.territory == QLocale::AnyTerritory) {
                return {};
            }
        } else if (part.size() < 5 && !(part.size() == 4 && part.front().isDigit())) {
            return {};
        }
    }
    if (language.code == QLocale::Chinese && language.script == QLocale::AnyScript) {
        switch (language.territory) {
        case QLocale::China:
        case QLocale::Singapore:
        case QLocale::Malaysia:
            language.script = QLocale::SimplifiedChineseScript;
            break;
        case QLocale::Taiwan:
        case QLocale::HongKong:
        case QLocale::Macao:
            language.script = QLocale::TraditionalChineseScript;
            break;
        default:
            break;
        }
    }
    return language;
}

QList<Language> recognizedLanguages(const QString &text, bool preferAlias = false)
{
    if (text.isEmpty()) {
        return {};
    }
    if (preferAlias) {
        if (const auto entry = languageNames().constFind(text); entry != languageNames().cend()) {
            return *entry;
        }
    }
    const Language language = languageCode(text);
    if (language.code != QLocale::AnyLanguage) {
        return {language};
    }
    if (const auto entry = languageNames().constFind(text); entry != languageNames().cend()) {
        return *entry;
    }
    if (const auto entry = localeNames().constFind(text); entry != localeNames().cend()) {
        return {*entry};
    }
    return {};
}

struct Token {
    QString text;
    qsizetype start;
    qsizetype end;
};

QList<Token> words(const QString &text)
{
    static const QRegularExpression word(uR"([\p{L}\p{M}\p{N}]+)"_s);
    QList<Token> result;
    auto matches = word.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result.append({match.captured(), match.capturedStart(), match.capturedEnd()});
    }
    return result;
}

bool releaseTag(const QString &text)
{
    static const QRegularExpression tag(
        uR"(^(?:[248]k|(?:360|480|540|576|720|1080|1440|2160|4320)[pi]|(?:8|10|12)bit|x26[45]|h26[45]|hevc|av1|avc|xvid|bluray|bdrip|brrip|bdremux|remux|dvdrip|hdtv|webrip|webdl|hdr(?:10)?|dv|aac|eac3|ac3|ddp|dts|truehd)$)"_s);
    return tag.match(text).hasMatch();
}

bool releasePair(const QString &first, const QString &second)
{
    return (first == u"web" && second == u"dl") || (first == u"blu" && second == u"ray")
        || ((first == u"8" || first == u"10" || first == u"12") && second == u"bit");
}

enum class Role { Full, Accessibility, Forced, Commentary };

struct Tags {
    QList<Language> languages;
    Role role = Role::Full;
};

void addLanguages(Tags &tags, const QList<Language> &languages)
{
    for (const Language &language : languages) {
        if (!tags.languages.contains(language)) {
            tags.languages.append(language);
        }
    }
}

std::optional<Tags> scanTags(const QString &text, const QList<Token> &tokens, qsizetype start, bool strict)
{
    static const QHash<QString, Role> roles = {
        {u"cc"_s, Role::Accessibility}, {u"sdh"_s, Role::Accessibility},
        {u"hearing impaired"_s, Role::Accessibility}, {u"closed captions"_s, Role::Accessibility},
        {u"descriptive audio"_s, Role::Accessibility}, {u"audio description"_s, Role::Accessibility},
        {u"descriptive"_s, Role::Accessibility}, {u"forced"_s, Role::Forced},
        {u"foreign only"_s, Role::Forced}, {u"signs"_s, Role::Forced}, {u"songs"_s, Role::Forced},
        {u"commentary"_s, Role::Commentary}, {u"commentaries"_s, Role::Commentary},
        {u"comment"_s, Role::Commentary}, {u"comm"_s, Role::Commentary}
    };
    static const QSet<QString> labels = {
        u"sub"_s, u"subs"_s, u"subtitle"_s, u"subtitles"_s, u"caption"_s, u"captions"_s,
        u"full"_s, u"default"_s, u"normal"_s, u"audio"_s, u"audio track"_s,
        u"original"_s, u"dub"_s, u"dubbed"_s, u"bilingual"_s, u"and"_s, u"双语"_s, u"雙語"_s
    };
    static const QSet<QString> commonWords = {
        u"am"_s, u"an"_s, u"as"_s, u"be"_s, u"by"_s, u"do"_s, u"he"_s, u"in"_s,
        u"is"_s, u"it"_s, u"me"_s, u"my"_s, u"no"_s, u"of"_s, u"or"_s, u"so"_s, u"to"_s
    };

    Tags result;
    for (qsizetype i = start; i < tokens.size();) {
        const Token &token = tokens[i];
        const bool hasNext = i + 1 < tokens.size();
        const QString phrase = hasNext ? token.text + u' ' + tokens[i + 1].text : QString{};
        if (const auto role = roles.constFind(phrase); role != roles.cend()) {
            result.role = std::max(result.role, *role);
            i += 2;
            continue;
        }
        if (const auto role = roles.constFind(token.text); role != roles.cend()) {
            result.role = std::max(result.role, *role);
            ++i;
            continue;
        }
        if (token.text == u"hi" && !result.languages.isEmpty() && token.start > 0 && text[token.start - 1] != u'&') {
            result.role = std::max(result.role, Role::Accessibility);
            ++i;
            continue;
        }
        if (hasNext && (labels.contains(phrase) || releasePair(token.text, tokens[i + 1].text))) {
            i += 2;
            continue;
        }
        if (labels.contains(token.text) || releaseTag(token.text)) {
            ++i;
            continue;
        }

        if (const auto names = languageNames().constFind(phrase); names != languageNames().cend()) {
            addLanguages(result, *names);
            i += 2;
            continue;
        }
        QString joined = token.text;
        qsizetype end = i + 1;
        while (end < tokens.size() && end <= i + 2 && tokens[end].start == tokens[end - 1].end + 1
               && (text[tokens[end - 1].end] == u'-' || text[tokens[end - 1].end] == u'_')) {
            const QString &part = tokens[end].text;
            const bool script = part.size() == 4 && QLocale::codeToScript(part) != QLocale::AnyScript;
            const bool region = (part.size() == 2 || (part.size() == 3 && part.front().isDigit()))
                && QLocale::codeToTerritory(part) != QLocale::AnyTerritory;
            if (!script && !region) {
                break;
            }
            const QString candidate = joined + u'-' + part;
            if (languageCode(candidate).code == QLocale::AnyLanguage) {
                break;
            }
            joined = candidate;
            ++end;
        }
        const auto languages = !strict && end == i + 1 && tokens.size() > 1 && commonWords.contains(token.text)
            ? QList<Language>{} : recognizedLanguages(joined, true);
        if (!languages.isEmpty()) {
            addLanguages(result, languages);
            i = end;
        } else if (strict) {
            return std::nullopt;
        } else {
            ++i;
        }
    }
    return result;
}

int languageScore(const Language &actual, const Language &wanted)
{
    if (actual.code != wanted.code) {
        return 0;
    }
    int score = 4;
    if (wanted.script != QLocale::AnyScript && actual.script != QLocale::AnyScript) {
        if (actual.script != wanted.script) {
            return 0;
        }
        score += 2;
    }
    if (wanted.territory != QLocale::AnyTerritory) {
        if (actual.territory == wanted.territory) {
            ++score;
        } else if (actual.territory != QLocale::AnyTerritory) {
            --score;
        }
    }
    return score;
}

int languageScore(const QList<Language> &actual, const Language &wanted)
{
    int best = 0;
    for (const Language &language : actual) {
        best = std::max(best, languageScore(language, wanted));
    }
    return best;
}

bool hasPrefix(const QList<Token> &tokens, const QList<Token> &prefix, qsizetype count)
{
    return count > 0 && tokens.size() >= count
        && std::equal(prefix.cbegin(), prefix.cbegin() + count, tokens.cbegin(),
                      [](const Token &left, const Token &right) { return left.text == right.text; });
}

qsizetype mediaIdentity(const QList<Token> &tokens)
{
    qsizetype count = tokens.size();
    while (count > 1) {
        if (releaseTag(tokens[count - 1].text)) {
            --count;
        } else if (count > 2 && releasePair(tokens[count - 2].text, tokens[count - 1].text)) {
            count -= 2;
        } else {
            break;
        }
    }
    return count;
}

QString nameKey(const QList<Token> &tokens, qsizetype count)
{
    QStringList parts;
    parts.reserve(count);
    for (qsizetype i = 0; i < count; ++i) {
        parts.append(tokens[i].text);
    }
    return parts.join(u' ');
}

struct Sidecar {
    QString path;
    QString stem;
    QString extension;
    int preference;
    Role role;
    int proximity;
};

QString externalName(const QString &filename)
{
    if (filename.startsWith(u'/') || !filename.contains(u"://")) {
        return QFileInfo(filename).completeBaseName();
    }
    return QFileInfo(QUrl(filename).fileName()).completeBaseName();
}

Tags trackTags(const QVariantMap &track)
{
    const QString title = normalized(track.value(u"title"_s).toString());
    Tags hints = *scanTags(title, words(title), 0, false);
    const QString filename = normalized(externalName(track.value(u"external-filename"_s).toString()));
    const auto filenameTokens = words(filename);
    for (qsizetype start = 1; start < filenameTokens.size(); ++start) {
        if (const auto suffix = scanTags(filename, filenameTokens, start, true)) {
            addLanguages(hints, suffix->languages);
            hints.role = std::max(hints.role, suffix->role);
            break;
        }
    }
    if (track.value(u"hearing-impaired"_s).toBool() || track.value(u"visual-impaired"_s).toBool()) {
        hints.role = std::max(hints.role, Role::Accessibility);
    }
    if (track.value(u"forced"_s).toBool()) {
        hints.role = std::max(hints.role, Role::Forced);
    }
    if (track.value(u"commentary"_s).toBool()) {
        hints.role = Role::Commentary;
    }

    const QString metadata = normalized(track.value(u"lang"_s).toString());
    if (const auto languages = recognizedLanguages(metadata); !languages.isEmpty()) {
        Tags result{languages, hints.role};
        for (Language &language : result.languages) {
            for (const Language &hint : hints.languages) {
                if (hint.code == language.code) {
                    if (language.script == QLocale::AnyScript) {
                        language.script = hint.script;
                    }
                    if (language.territory == QLocale::AnyTerritory) {
                        language.territory = hint.territory;
                    }
                }
            }
        }
        return result;
    }
    return hints;
}

}

QStringList TrackPolicy::externalFiles(const QString &localMediaPath, const QString &language)
{
    static const QSet<QString> subtitleExtensions = {
        u"ass"_s, u"ssa"_s, u"srt"_s, u"sup"_s, u"sub"_s, u"idx"_s, u"vtt"_s, u"webvtt"_s,
        u"smi"_s, u"sami"_s, u"usf"_s, u"mks"_s, u"ttml"_s, u"dfxp"_s, u"lrc"_s,
        u"mpl"_s, u"mpl2"_s, u"pjs"_s, u"rt"_s, u"scc"_s, u"jss"_s
    };
    static const QSet<QString> mediaExtensions = {
        u"mkv"_s, u"mp4"_s, u"m4v"_s, u"mov"_s, u"webm"_s, u"avi"_s, u"wmv"_s, u"asf"_s, u"flv"_s,
        u"mpg"_s, u"mpeg"_s, u"ts"_s, u"m2ts"_s, u"mts"_s, u"vob"_s, u"ogv"_s, u"mxf"_s, u"3gp"_s,
        u"mp3"_s, u"m4a"_s, u"flac"_s, u"opus"_s, u"ogg"_s, u"wav"_s, u"aac"_s
    };
    if (!QDir::isAbsolutePath(localMediaPath)) {
        return {};
    }

    const QFileInfo media(localMediaPath);
    const QString mediaStem = normalized(media.completeBaseName());
    const auto mediaTokens = words(mediaStem);
    const auto identity = mediaIdentity(mediaTokens);
    if (mediaTokens.isEmpty()) {
        return {};
    }

    const Language wanted = recognizedLanguages(normalized(language)).value(0);
    QList<Sidecar> matches;
    QSet<QString> vobsubIndexes;
    const auto files = media.absoluteDir().entryInfoList(QDir::Files | QDir::Readable, QDir::NoSort);
    QSet<QString> peerNames;
    for (const QFileInfo &file : files) {
        if (file.absoluteFilePath() != media.absoluteFilePath() && mediaExtensions.contains(file.suffix().toLower())) {
            const auto tokens = words(normalized(file.completeBaseName()));
            peerNames.insert(nameKey(tokens, tokens.size()));
        }
    }
    for (const QFileInfo &file : files) {
        const QString extension = file.suffix().toLower();
        if (file.absoluteFilePath() == media.absoluteFilePath() || !subtitleExtensions.contains(extension)) {
            continue;
        }
        const QString stem = normalized(file.completeBaseName());
        const auto tokens = words(stem);
        const bool full = hasPrefix(tokens, mediaTokens, mediaTokens.size());
        if (!full && !hasPrefix(tokens, mediaTokens, identity)) {
            continue;
        }
        const qsizetype prefix = full ? mediaTokens.size() : identity;
        const auto suffix = scanTags(stem, tokens, prefix, true);
        if (!suffix) {
            continue;
        }
        // An apparent language tag can also be part of another video's title.
        bool matchesPeer = false;
        for (qsizetype length = prefix + 1; length <= tokens.size() && !matchesPeer; ++length) {
            matchesPeer = peerNames.contains(nameKey(tokens, length));
        }
        if (matchesPeer) {
            continue;
        }
        const int score = languageScore(suffix->languages, wanted);
        const int preference = wanted.code == QLocale::AnyLanguage ? 0 : (score > 0 ? score + 1 : suffix->languages.isEmpty() ? 1 : 0);
        const int proximity = stem == mediaStem ? 3 : full ? 2 : 1;
        matches.append({file.absoluteFilePath(), stem, extension, preference, suffix->role, proximity});
        if (extension == u"idx") {
            vobsubIndexes.insert(stem);
        }
    }

    std::sort(matches.begin(), matches.end(), [](const Sidecar &left, const Sidecar &right) {
        const auto leftRank = std::tuple{left.preference, -int(left.role), left.proximity};
        const auto rightRank = std::tuple{right.preference, -int(right.role), right.proximity};
        if (leftRank != rightRank) {
            return leftRank > rightRank;
        }
        const int byName = QString::compare(left.path, right.path, Qt::CaseInsensitive);
        return byName != 0 ? byName < 0 : left.path < right.path;
    });

    QStringList result;
    for (const Sidecar &entry : matches) {
        if (entry.extension != u"sub" || !vobsubIndexes.contains(entry.stem)) {
            result.append(entry.path);
        }
    }
    return result;
}

int TrackPolicy::choose(const QVariantList &tracks, const QString &type, const QString &language)
{
    const Language wanted = recognizedLanguages(normalized(language)).value(0);
    if (wanted.code == QLocale::AnyLanguage || (type != u"audio" && type != u"sub")) {
        return -1;
    }

    int chosen = -1;
    std::tuple<bool, int, int, bool> best{};
    for (const QVariant &entry : tracks) {
        const QVariantMap track = entry.toMap();
        bool validId = false;
        const int id = track.value(u"id"_s).toInt(&validId);
        if (!validId || id <= 0 || track.value(u"type"_s).toString() != type) {
            continue;
        }

        const bool external = type == u"sub" && (track.value(u"external"_s).toBool()
            || !track.value(u"external-filename"_s).toString().isEmpty());
        const Tags tags = trackTags(track);
        const int score = languageScore(tags.languages, wanted);
        if (!external && score == 0) {
            continue;
        }

        const auto rank = std::tuple{external, score, -int(tags.role), track.value(u"default"_s).toBool()};
        if (chosen < 0 || rank > best) {
            chosen = id;
            best = rank;
        }
    }
    return chosen;
}

QStringList TrackPolicy::languageCodes(const QString &labels)
{
    const auto text = normalized(labels);
    const Tags tags = *scanTags(text, words(text), 0, false);
    QStringList codes;
    for (const Language &lang : tags.languages) {
        QString code = QLocale::languageToCode(lang.code);
        if (lang.code == QLocale::Chinese && lang.script != QLocale::AnyScript)
            code += u'-' + QLocale::scriptToCode(lang.script);
        if (!code.isEmpty() && !codes.contains(code))
            codes << code;
    }
    return codes;
}

QString TrackPolicy::subtitleSample(const QVariantMap &track, const QString &preferred)
{
    const auto preferredLanguage = recognizedLanguages(normalized(preferred)).value(0);
    const auto lang = trackTags(track).languages.value(0, preferredLanguage);
    switch (lang.code) {
    case QLocale::Chinese:
    case QLocale::Cantonese: {
        auto script = lang.script;
        if (script == QLocale::AnyScript && preferredLanguage.code == lang.code)
            script = preferredLanguage.script;
        return script == QLocale::TraditionalChineseScript || lang.code == QLocale::Cantonese
            ? u"繁體中文說話"_s : u"简体中文说话"_s;
    }
    case QLocale::Japanese: return u"日本語あいうアイウ"_s;
    case QLocale::Korean: return u"한국어자막"_s;
    case QLocale::AnyLanguage: return {};
    default: return QLocale(lang.code).nativeLanguageName();
    }
}
