#include "SubtitleDocument.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringConverter>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype MaxBytes = 4 * 1024 * 1024;

enum class Format { Srt, Vtt, Ass };

class Lines
{
public:
    explicit Lines(QStringView text) : m_text(text) {}

    bool empty() const { return m_text.isEmpty(); }
    QStringView remaining() const { return m_text; }

    QStringView take()
    {
        const qsizetype newline = m_text.indexOf(u'\n');
        if (newline < 0) {
            const auto line = m_text;
            m_text = {};
            return line;
        }
        const auto line = m_text.first(newline);
        m_text = m_text.sliced(newline + 1);
        return line;
    }

    QStringView block()
    {
        while (!empty()) {
            const auto start = m_text;
            if (take().trimmed().isEmpty()) {
                continue;
            }
            while (!empty()) {
                const qsizetype size = start.size() - m_text.size();
                if (take().trimmed().isEmpty()) {
                    return start.first(size - 1);
                }
            }
            return start.endsWith(u'\n') ? start.chopped(1) : start;
        }
        return {};
    }

private:
    QStringView m_text;
};

bool cleanText(const QString &text)
{
    if (!text.isValidUtf16()) {
        return false;
    }
    for (const QChar c : text) {
        if ((c.category() == QChar::Other_Control && c != u'\t' && c != u'\n' && c != u'\r')
            || c == QChar::ReplacementCharacter || c == QChar(0xfffe) || c == QChar(0xffff)) {
            return false;
        }
    }
    static const QRegularExpression html(
        uR"(<(?:!doctype\b|/?(?:html|head|body|script|iframe)\b))"_s,
        QRegularExpression::CaseInsensitiveOption);
    return !html.match(text).hasMatch();
}

bool head(QStringView line, QStringView keyword)
{
    return line.startsWith(keyword)
        && (line.size() == keyword.size() || line[keyword.size()] == u' ' || line[keyword.size()] == u'\t');
}

class LanguageSample
{
public:
    void add(QStringView text, Format format)
    {
        // Keep scanning scripts throughout the document, and bound the work per token.
        QString word;
        word.reserve(16);
        bool mayContainTags = true;
        for (qsizetype i = 0; i < text.size(); ++i) {
            const QChar c = text[i];
            const bool tag = format == Format::Ass
                ? c == u'{' && i + 1 < text.size() && text[i + 1] == u'\\'
                : c == u'<';
            if (tag && mayContainTags) {
                const qsizetype end = text.indexOf(format == Format::Ass ? u'}' : u'>', i + 1);
                if (end >= 0) {
                    i = end;
                    continue;
                }
                mayContainTags = false;
            }
            if (format == Format::Ass && c == u'\\' && i + 1 < text.size()
                && (text[i + 1] == u'N' || text[i + 1] == u'n' || text[i + 1] == u'h')) {
                ++i;
                countWord(word);
                continue;
            }
            if ((c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z')) {
                ++m_latin;
                if (word.size() < 16) {
                    word += c.toLower();
                }
                continue;
            }
            countWord(word);
            if (c.script() == QChar::Script_Han) {
                ++m_han;
                if (simplified().contains(c)) {
                    ++m_simplified;
                } else if (traditional().contains(c)) {
                    ++m_traditional;
                } else if (commonHan().contains(c)) {
                    ++m_commonHan;
                }
            } else if (c.isLetter()) {
                if (c.script() == QChar::Script_Latin) {
                    ++m_accentedLatin;
                } else {
                    ++m_other;
                }
            }
        }
        countWord(word);
    }

    QString bilingualChinese() const
    {
        if (m_han < 20 || m_other * 10 > m_han || m_englishWords < 8
            || m_englishWords * 7 < m_latinWords || knownHan() < m_han / 5)
            return {};
        if (m_simplified >= 5 && m_simplified >= 4 * m_traditional)
            return u"zh-Hans"_s;
        if (m_traditional >= 5 && m_traditional >= 4 * m_simplified)
            return u"zh-Hant"_s;
        return {};
    }

    QString language() const
    {
        if (m_other > 0 || m_accentedLatin * 20 > m_latin) {
            return {};
        }
        if (m_han >= 2 && m_han >= m_latin / 2 && knownHan() >= 1) {
            if (m_latin >= 8 && m_latinWords >= 2 && (m_englishWords >= 2 || m_latin * 8 >= m_han)) {
                return {};
            }
            if (m_simplified >= 2 && m_simplified >= 3 * m_traditional) {
                return u"zh-Hans"_s;
            }
            if (m_traditional >= 2 && m_traditional >= 3 * m_simplified) {
                return u"zh-Hant"_s;
            }
            return u"zh"_s;
        }
        if (m_han == 0 && m_latin >= 8 && m_englishWords >= 2
            && m_englishWords * 5 >= m_latinWords) {
            return u"en"_s;
        }
        return {};
    }

    int legacyScore(bool big5) const
    {
        if (knownHan() < 2 || knownHan() * 5 < m_han || m_other > m_han / 4) {
            return 0;
        }
        return 2 * knownHan() + (big5 ? m_traditional : m_simplified)
            - (big5 ? m_simplified : m_traditional) - 2 * m_other;
    }

private:
    static constexpr QStringView simplified()
    {
        return u"这们发后会过还对时个来为说么听见实当问间点进样边开关话语体"
               u"觉认让请门长东车书爱学国话场别难万无气经声从两总应电给没"
               u"许连远运带记离现讲实战钱买卖断号员办头转儿谁师乐张写业医"
               u"选获欢动静马飞鱼鸟龙义区广丽际换乡层楼梦云争万岁与亲归师伤";
    }

    static constexpr QStringView traditional()
    {
        return u"這們發後會過還對時個來為說麼聽見實當問間點進樣邊開關話語體"
               u"覺認讓請門長東車書愛學國場別難萬無氣經聲從兩總應電給裡沒"
               u"許連遠運帶記離現講實戰錢買賣斷號員辦頭轉兒誰師樂張寫業醫"
               u"選獲歡動靜馬飛魚鳥龍義區廣麗際換鄉層樓夢雲爭萬歲與親歸師傷";
    }

    static constexpr QStringView commonHan()
    {
        return u"的一是不了在人有我他你她和可以就也到都要那在好上如知道只"
               u"想下所起用心今天把此很中大可能看出得多生同自日走回去真先"
               u"果然什最成其因由前面感美更加次全作正新老高西位友家手分每"
               u"早晚元男女人夫子回明界世正在字幕你好再送理看看新";
    }

    void countWord(QString &word)
    {
        if (word.isEmpty()) {
            return;
        }
        static const QSet<QString> english = {
            u"all"_s, u"am"_s, u"are"_s, u"as"_s, u"at"_s, u"be"_s, u"but"_s, u"can"_s,
            u"did"_s, u"do"_s, u"for"_s, u"from"_s, u"have"_s, u"he"_s, u"hello"_s, u"here"_s,
            u"how"_s, u"i"_s, u"in"_s, u"is"_s, u"it"_s, u"just"_s, u"me"_s, u"my"_s,
            u"of"_s, u"on"_s, u"our"_s, u"she"_s, u"so"_s, u"that"_s, u"the"_s, u"their"_s,
            u"them"_s, u"then"_s, u"these"_s, u"they"_s, u"this"_s, u"to"_s, u"was"_s,
            u"we"_s, u"were"_s, u"what"_s, u"when"_s, u"where"_s, u"who"_s, u"will"_s,
            u"with"_s, u"world"_s, u"would"_s, u"yes"_s, u"you"_s, u"your"_s
        };
        ++m_latinWords;
        m_englishWords += english.contains(word);
        word.resize(0);
    }

    int knownHan() const { return m_commonHan + m_simplified + m_traditional; }

    int m_han = 0;
    int m_commonHan = 0;
    int m_simplified = 0;
    int m_traditional = 0;
    int m_other = 0;
    int m_latin = 0;
    int m_accentedLatin = 0;
    int m_latinWords = 0;
    int m_englishWords = 0;
};

bool unsignedDigits(QStringView text)
{
    return !text.isEmpty() && std::all_of(text.begin(), text.end(), [](QChar c) {
        return c >= u'0' && c <= u'9';
    });
}

std::optional<qint64> timestamp(QStringView stamp, Format format)
{
    const bool ass = format == Format::Ass;
    const qsizetype fractionDigits = ass ? 2 : 3;
    const qsizetype delimiter = stamp.size() - fractionDigits - 1;
    if (delimiter < 5 || (stamp[delimiter] != u'.' && (format != Format::Srt || stamp[delimiter] != u','))) {
        return {};
    }
    const QStringView fraction = stamp.last(fractionDigits);
    const QStringView seconds = stamp.sliced(delimiter - 2, 2);
    const QStringView minutes = stamp.sliced(delimiter - 5, 2);
    const QStringView hours = delimiter >= 7 ? stamp.first(delimiter - 6) : QStringView{};
    if (!unsignedDigits(fraction) || !unsignedDigits(seconds) || !unsignedDigits(minutes)
        || stamp[delimiter - 3] != u':' || delimiter == 6
        || (hours.isEmpty() && format != Format::Vtt)
        || (!hours.isEmpty() && (!unsignedDigits(hours) || hours.size() > 6 || stamp[delimiter - 6] != u':'))
        || minutes.toInt() >= 60 || seconds.toInt() >= 60) {
        return {};
    }
    return ((hours.toLongLong() * 60 + minutes.toInt()) * 60 + seconds.toInt()) * 1000
        + fraction.toInt() * (ass ? 10 : 1);
}

QString renderTime(qint64 millis, Format format)
{
    const bool ass = format == Format::Ass;
    return u"%1:%2:%3%4%5"_s.arg(millis / 3600000, ass ? 1 : 2, 10, u'0')
        .arg(millis / 60000 % 60, 2, 10, u'0').arg(millis / 1000 % 60, 2, 10, u'0')
        .arg(format == Format::Srt ? u',' : u'.')
        .arg(millis % 1000 / (ass ? 10 : 1), ass ? 2 : 3, 10, u'0');
}

struct Timing {
    qint64 start;
    qint64 end;
    bool valid() const { return start >= 0 && end > start; }
};

Timing timing(QStringView start, QStringView end, Format format)
{
    return {timestamp(start.trimmed(), format).value_or(-1), timestamp(end.trimmed(), format).value_or(-1)};
}

struct Inspector {
    qint64 delay;
    double duration;
    LanguageSample sample;
    int cues = 0;
    qint64 lastEnd = 0;

    bool accept(Timing &times, QStringView payload, Format format)
    {
        const double tolerance = std::clamp(duration * 0.05, 5.0, 30.0);
        if (!times.valid() || payload.trimmed().isEmpty()
            || (std::isfinite(duration) && duration > 0 && (times.end + delay) / 1000.0 > duration + tolerance)) {
            return false;
        }
        times.start = std::max<qint64>(0, times.start + delay);
        times.end += delay;
        if (times.end > 0) {
            ++cues;
            lastEnd = std::max(lastEnd, times.end);
            sample.add(payload, format);
        }
        return true;
    }
};

void addVttPayload(QString &out, QStringView payload, qint64 start, qint64 delay)
{
    static const QRegularExpression timeTag(uR"(<((?:[0-9]{1,6}:)?[0-9]{2}:[0-9]{2}\.[0-9]{3})>)"_s);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    auto matches = timeTag.globalMatchView(payload);
#else
    auto matches = timeTag.globalMatch(payload.toString());
#endif
    qsizetype pos = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        out += payload.sliced(pos, match.capturedStart() - pos);
        const auto time = timestamp(match.capturedView(1), Format::Vtt);
        if (!time) {
            out += match.capturedView();
        } else if (*time + delay > start) {
            out += u'<' + renderTime(*time + delay, Format::Vtt) + u'>';
        }
        pos = match.capturedEnd();
    }
    out += payload.sliced(pos);
}

QStringView nextSrtCue(QStringView &block)
{
    // Some SRT writers omit the blank line between otherwise complete cues.
    static const QRegularExpression clockLine(uR"(^[0-9]{1,6}:[0-9]{2}:[0-9]{2}[,.][0-9]{3}[ \t]*-->)"_s);
    Lines lines(block);
    if (unsignedDigits(lines.take().trimmed())) {
        lines.take();
    }
    const auto payload = lines.remaining();
    QStringView previousIndex;
    while (!lines.empty()) {
        const auto remaining = lines.remaining();
        const auto line = lines.take().trimmed();
        if (line.contains(u"-->") && clockLine.match(line.first(std::min<qsizetype>(line.size(), 64)).toString()).hasMatch()) {
            const auto next = previousIndex.isEmpty() ? remaining : previousIndex;
            const auto cue = block.first(next.begin() - block.begin() - 1);
            block = next;
            return cue;
        }
        previousIndex = remaining.begin() != payload.begin() && unsignedDigits(line) ? remaining : QStringView{};
    }
    return std::exchange(block, {});
}

bool inspectBlocks(QStringView text, Format format, Inspector &inspector, QString &out)
{
    Lines lines(text);
    const bool vtt = format == Format::Vtt;
    if (vtt) {
        const auto header = lines.block();
        if (header.contains(u"-->")) {
            return false;
        }
        if (inspector.delay) {
            out += header;
            out += u"\n\n";
        }
    }

    QStringView remaining;
    while (!lines.empty() || !remaining.isEmpty()) {
        if (remaining.isEmpty()) {
            remaining = lines.block();
        }
        const auto block = vtt ? std::exchange(remaining, {}) : nextSrtCue(remaining);
        if (block.isEmpty()) {
            break;
        }
        Lines cue(block);
        QStringView timeLine = cue.take().trimmed();
        if (vtt && (head(timeLine, u"NOTE") || timeLine == u"STYLE" || timeLine == u"REGION")) {
            if (inspector.delay) {
                out += block;
                out += u"\n\n";
            }
            continue;
        }

        QStringView identifier;
        if (!timeLine.contains(u"-->")) {
            identifier = timeLine;
            if (!vtt && !unsignedDigits(identifier)) {
                return false;
            }
            timeLine = cue.take().trimmed();
        }

        const qsizetype arrow = timeLine.indexOf(u"-->");
        if (arrow < 0) {
            return false;
        }
        const QStringView start = timeLine.first(arrow);
        const QStringView rest = timeLine.sliced(arrow + 3).trimmed();
        const auto separator = std::find_if(rest.begin(), rest.end(), [](QChar c) { return c.isSpace(); });
        const qsizetype endLength = separator - rest.begin();
        const QStringView settings = rest.sliced(endLength);
        const auto payload = cue.remaining();
        auto times = timing(start, rest.first(endLength), format);
        static const QRegularExpression coordinates(uR"(^[ \t]+X1:[0-9]+[ \t]+X2:[0-9]+[ \t]+Y1:[0-9]+[ \t]+Y2:[0-9]+$)"_s);
        if ((!vtt && !settings.isEmpty() && (settings.size() > 128 || !coordinates.match(settings.toString()).hasMatch()))
            || (vtt && payload.contains(u"-->")) || !inspector.accept(times, payload, format)) {
            return false;
        }
        if (inspector.delay && times.end > 0) {
            if (!identifier.isEmpty()) {
                out += identifier;
                out += u'\n';
            }
            out += renderTime(times.start, format) + u" --> "_s + renderTime(times.end, format);
            out += settings;
            out += u'\n';
            if (vtt) {
                addVttPayload(out, payload, times.start, inspector.delay);
            } else {
                out += payload;
            }
            out += u"\n\n";
        }
    }
    return true;
}

bool inspectAss(QStringView text, Inspector &inspector, QString &out, QString &extension)
{
    Lines lines(text);
    bool events = false;
    int startField = 1;
    int endField = 2;
    int textField = 9;
    while (!lines.empty()) {
        const QStringView line = lines.take();
        const QStringView trimmed = line.trimmed();
        if (trimmed.startsWith(u'[') && trimmed.endsWith(u']')) {
            events = trimmed.compare(u"[Events]", Qt::CaseInsensitive) == 0;
            if (trimmed.compare(u"[V4 Styles]", Qt::CaseInsensitive) == 0) {
                extension = u"ssa"_s;
            }
        } else if (trimmed.compare(u"ScriptType: v4.00", Qt::CaseInsensitive) == 0) {
            extension = u"ssa"_s;
        } else if (events && trimmed.startsWith(u"Format:", Qt::CaseInsensitive)) {
            if (trimmed.size() > 1024) {
                return false;
            }
            const auto fields = trimmed.sliced(7).toString().toLower().split(u',');
            startField = endField = textField = -1;
            for (int i = 0; i < fields.size(); ++i) {
                const auto field = fields[i].trimmed();
                if (field == u"start") {
                    startField = i;
                } else if (field == u"end") {
                    endField = i;
                } else if (field == u"text") {
                    textField = i;
                }
            }
            if (startField < 0 || endField < 0 || textField != fields.size() - 1) {
                return false;
            }
        } else if (events && trimmed.startsWith(u"Dialogue:", Qt::CaseInsensitive)) {
            qsizetype pos = trimmed.begin() - line.begin() + 9;
            QStringView start, end;
            for (int i = 0; i < textField; ++i) {
                const qsizetype comma = line.indexOf(u',', pos);
                if (comma < 0) {
                    return false;
                }
                if (i == startField) {
                    start = line.sliced(pos, comma - pos);
                } else if (i == endField) {
                    end = line.sliced(pos, comma - pos);
                }
                pos = comma + 1;
            }
            auto times = timing(start, end, Format::Ass);
            if (!inspector.accept(times, line.sliced(pos), Format::Ass)) {
                return false;
            }
            if (inspector.delay) {
                if (times.end > 0) {
                    if (start.begin() < end.begin()) {
                        out += line.first(start.begin() - line.begin());
                        out += renderTime(times.start, Format::Ass);
                        out += line.sliced(start.end() - line.begin(), end.begin() - start.end());
                        out += renderTime(times.end, Format::Ass);
                        out += line.sliced(end.end() - line.begin());
                    } else {
                        out += line.first(end.begin() - line.begin());
                        out += renderTime(times.end, Format::Ass);
                        out += line.sliced(end.end() - line.begin(), start.begin() - end.end());
                        out += renderTime(times.start, Format::Ass);
                        out += line.sliced(start.end() - line.begin());
                    }
                    out += u'\n';
                }
                continue;
            }
        }
        if (inspector.delay) {
            out += line;
            out += u'\n';
        }
    }
    return true;
}

struct Candidate {
    SubtitleDocument::Result result;
    int legacyScore = 0;
};

Candidate inspectText(QString text, double duration, int delay, int legacyEncoding = 0)
{
    if (!cleanText(text)) {
        return {};
    }
    // Some bilingual SRT writers insert a lone LF before a translation
    // in an otherwise CRLF file. Preserve separators before cue IDs/clocks.
    const auto trimmed = QStringView(text).trimmed();
    if (!trimmed.isEmpty() && trimmed.front().isDigit() && text.contains(u"\r\n\n")) {
        static const QRegularExpression extraLine(uR"(\r\n\n(?=[^0-9 \t\r\n]))"_s);
        text.replace(extraLine, u"\r\n"_s);
    }
    text.replace(u"\r\n"_s, u"\n"_s).replace(u'\r', u'\n');
    Lines lines(text);
    QStringView first;
    do {
        first = lines.take().trimmed();
    } while (first.isEmpty() && !lines.empty());
    Format format = head(first, u"WEBVTT") ? Format::Vtt : Format::Srt;
    const bool assComment = first.startsWith(u';');
    while (assComment && !lines.empty() && (first.isEmpty() || first.startsWith(u';'))) {
        first = lines.take().trimmed();
    }
    if (first.compare(u"[Script Info]", Qt::CaseInsensitive) == 0) {
        format = Format::Ass;
    }
    const qint64 actualDelay = format == Format::Ass ? std::llround(delay / 10.0) * 10 : delay;
    Inspector inspector{actualDelay, duration, {}};
    QString extension = format == Format::Ass ? u"ass"_s : format == Format::Vtt ? u"vtt"_s : u"srt"_s;
    QString shifted;
    if (actualDelay) {
        shifted.reserve(text.size());
    }
    const bool valid = format == Format::Ass ? inspectAss(text, inspector, shifted, extension)
                                            : inspectBlocks(text, format, inspector, shifted);
    if (!valid || inspector.cues == 0) {
        return {};
    }
    const int legacyScore = legacyEncoding ? inspector.sample.legacyScore(legacyEncoding == 950) : 0;
    if (legacyEncoding && legacyScore <= 0) {
        return {};
    }
    QByteArray utf8 = (actualDelay ? shifted : text).toUtf8();
    if (utf8.size() > MaxBytes) {
        return {};
    }
    return {{std::move(utf8), std::move(extension), inspector.cues, inspector.lastEnd / 1000.0,
             inspector.sample.language(), inspector.sample.bilingualChinese()}, legacyScore};
}

QString decodeLegacy(QByteArrayView data, const char *name, int encoding)
{
    QStringDecoder decoder(name, QStringConverter::Flag::Stateless);
    if (decoder.isValid()) {
        QString text = decoder(data);
        return decoder.hasError() ? QString{} : text;
    }
#ifdef Q_OS_WIN
    const int length = MultiByteToWideChar(encoding, MB_ERR_INVALID_CHARS, data.data(), int(data.size()), nullptr, 0);
    if (length > 0) {
        QString text(length, Qt::Uninitialized);
        if (MultiByteToWideChar(encoding, MB_ERR_INVALID_CHARS, data.data(), int(data.size()),
                                reinterpret_cast<wchar_t *>(text.data()), length) == length) {
            return text;
        }
    }
#else
    Q_UNUSED(encoding)
#endif
    return {};
}

}

SubtitleDocument::Result SubtitleDocument::inspect(const QByteArray &data, double duration, int delayMs)
{
    if (data.isEmpty() || data.size() > MaxBytes) {
        return {};
    }

    const bool utf16 = data.startsWith("\xff\xfe") || data.startsWith("\xfe\xff");
    QStringDecoder decoder(utf16 ? QStringConverter::Utf16 : QStringConverter::Utf8,
                           QStringConverter::Flag::Stateless);
    QString text = decoder(data);
    if (!decoder.hasError()) {
        return inspectText(std::move(text), duration, delayMs).result;
    }
    if (utf16 || data.startsWith("\xef\xbb\xbf") || data.contains('\0')) {
        return {};
    }

    auto gb = inspectText(decodeLegacy(data, "GB18030", 54936), duration, delayMs, 54936);
    auto big5 = inspectText(decodeLegacy(data, "Big5", 950), duration, delayMs, 950);
    return gb.legacyScore >= big5.legacyScore ? std::move(gb.result) : std::move(big5.result);
}
