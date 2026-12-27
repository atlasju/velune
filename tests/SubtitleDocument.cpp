#include "playback/SubtitleDocument.h"

#include <QStringConverter>
#include <QtTest>

using namespace Qt::StringLiterals;

namespace {

QByteArray srt(QByteArrayView text)
{
    return QByteArray("1\r\n00:00:01,000 --> 00:00:03,250\r\n") + QByteArray(text.data(), text.size()) + "\r\n";
}

constexpr auto AssHeader =
    "[Script Info]\nScriptType: v4.00+\n\n"
    "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";

}

class SubtitleDocumentTest : public QObject
{
    Q_OBJECT

private slots:
    void textEncoding();
    void legacyChinese_data();
    void legacyChinese();
    void otherLanguages();
    void mixedBilingualLineEndings();
    void shiftsSrt();
    void shiftsVtt();
    void shiftsAss();
    void rejectsInvalid_data();
    void rejectsInvalid();
    void nearSizeLimit();
};

void SubtitleDocumentTest::textEncoding()
{
    const QByteArray source = srt("This is an English subtitle.");
    QStringEncoder littleEndian(QStringConverter::Utf16LE, QStringConverter::Flag::WriteBom);
    QStringEncoder bigEndian(QStringConverter::Utf16BE, QStringConverter::Flag::WriteBom);
    const QString wide = QString::fromUtf8(source);
    const QList<QByteArray> inputs = {
        source, QByteArray("\xef\xbb\xbf") + source, littleEndian(wide), bigEndian(wide)
    };
    for (const auto &data : inputs) {
        const auto result = SubtitleDocument::inspect(data, 5);
        QCOMPARE(result.extension, u"srt"_s);
        QCOMPARE(result.cues, 1);
        QCOMPARE(result.lastEnd, 3.25);
        QCOMPARE(result.language, u"en"_s);
        QCOMPARE(result.utf8, QByteArray("1\n00:00:01,000 --> 00:00:03,250\nThis is an English subtitle.\n"));
    }
}

void SubtitleDocumentTest::mixedBilingualLineEndings()
{
    const auto input = QByteArray("1\r\n00:00:01,000 --> 00:00:03,000\r\n\n欢迎回来。\r\n\nWelcome back.\r\n\n"
                                  "2\r\n00:00:04,000 --> 00:00:05,000\r\nNext.\r\n");
    const auto result = SubtitleDocument::inspect(input, 6);
    QCOMPARE(result.cues, 2);
    QVERIFY(result.utf8.contains("欢迎回来。\nWelcome back.\n\n2\n"));
    auto invalid = input;
    invalid.replace("00:00:05,000", "00:10:05,000");
    QVERIFY(SubtitleDocument::inspect(invalid, 6).utf8.isEmpty());
}

void SubtitleDocumentTest::legacyChinese_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<QString>("line");
    QTest::addColumn<QString>("language");

    QTest::newRow("GB18030") << QByteArray::fromHex("d5e2cac7bcf2cce5d6d0cec4d7d6c4bba3acced2c3c7c0b4bfb4bfb4a1a3")
        << u"这是简体中文字幕，我们来看看。"_s << u"zh-Hans"_s;
    QTest::newRow("Big5") << QByteArray::fromHex("b36fac4fc163c5e9a4a4a4e5a672b9f5a141a7daadcca8d3acddacdda143")
        << u"這是繁體中文字幕，我們來看看。"_s << u"zh-Hant"_s;
}

void SubtitleDocumentTest::legacyChinese()
{
#ifndef Q_OS_WIN
    if (!QStringDecoder("GB18030").isValid() || !QStringDecoder("Big5").isValid()) {
        QSKIP("This Qt installation does not provide legacy Chinese decoders");
    }
#endif
    QFETCH(QByteArray, bytes);
    QFETCH(QString, line);
    QFETCH(QString, language);
    const auto result = SubtitleDocument::inspect(srt(bytes), 5);
    QCOMPARE(result.extension, u"srt"_s);
    QCOMPARE(result.language, language);
    QVERIFY(result.utf8.contains(line.toUtf8()));
}

void SubtitleDocumentTest::otherLanguages()
{
    const auto detected = [](const QString &text) {
        return SubtitleDocument::inspect(srt(text.toUtf8()), 5).language;
    };
    QCOMPARE(detected(u"你好，今天大家都在家。"_s), u"zh"_s);
    QVERIFY(detected(u"这是一条中文字幕。\nThis is a Chinese subtitle."_s).isEmpty());
    const auto dual = srt("这是今天的故事，听见了吗？我们应该还是可以去看看的。\n"
                          "This is the story. Can you hear me? We can still go and see it.");
    QCOMPARE(SubtitleDocument::inspect(dual, 5).bilingualChinese, u"zh-Hans"_s);
    QVERIFY(detected(u"今日もよろしくお願いします。"_s).isEmpty());
    QVERIFY(detected(u"Ceci est un exemple de sous-titres."_s).isEmpty());
    QVERIFY(detected(u"Привет, как у тебя дела?"_s).isEmpty());
}

void SubtitleDocumentTest::shiftsSrt()
{
    const QByteArray twoCues =
        "1\n00:00:00,050 --> 00:00:00,500\nDrop this cue.\n\n"
        "2\n00:00:01,000 --> 00:00:03,250\nThis is the second cue.\n";
    const auto advanced = SubtitleDocument::inspect(twoCues, 5, -1500);
    QCOMPARE(advanced.cues, 1);
    QCOMPARE(advanced.lastEnd, 1.75);
    QCOMPARE(advanced.utf8, QByteArray("2\n00:00:00,000 --> 00:00:01,750\nThis is the second cue.\n\n"));
    QVERIFY(SubtitleDocument::inspect(twoCues, 5, -3500).utf8.isEmpty());

    QByteArray withoutSeparator = twoCues;
    withoutSeparator.replace("cue.\n\n2", "cue.\n2");
    const auto delayed = SubtitleDocument::inspect(withoutSeparator, 5, 750);
    QCOMPARE(delayed.cues, 2);
    QCOMPARE(delayed.lastEnd, 4.0);
    QVERIFY(delayed.utf8.contains("00:00:01,750 --> 00:00:04,000"));
}

void SubtitleDocumentTest::shiftsVtt()
{
    const QByteArray source =
        "WEBVTT Test\n\n"
        "NOTE Test fixture\n00:20.000 --> 00:30.000\n\n"
        "character\n00:01.000 --> 00:04.250 line:10%\n"
        "<v Anna>This <00:01.200>is <00:02.500>an example.\n";
    const auto result = SubtitleDocument::inspect(source, 5, -1500);
    QCOMPARE(result.extension, u"vtt"_s);
    QCOMPARE(result.cues, 1);
    QCOMPARE(result.lastEnd, 2.75);
    QVERIFY(result.utf8.contains("00:20.000 --> 00:30.000"));
    QVERIFY(result.utf8.contains("character\n00:00:00.000 --> 00:00:02.750 line:10%"));
    QVERIFY(result.utf8.contains("<v Anna>This is <00:00:01.000>an example."));
}

void SubtitleDocumentTest::shiftsAss()
{
    const QByteArray source = QByteArray(AssHeader)
        + "Comment: 0,0:48:00.00,0:48:10.00,Default,,0,0,0,,Comment\n"
          "Dialogue: 0,0:00:05.00,0:00:08.25,Default,,0,0,0,,{\\i1}Hello, world.\n";
    const auto result = SubtitleDocument::inspect(source, 10, 247);
    QCOMPARE(result.extension, u"ass"_s);
    QCOMPARE(result.language, u"en"_s);
    QCOMPARE(result.cues, 1);
    QCOMPARE(result.lastEnd, 8.5);
    QVERIFY(result.utf8.contains("Dialogue: 0,0:00:05.25,0:00:08.50,Default,,0,0,0,,{\\i1}Hello, world."));
    QVERIFY(result.utf8.contains("Comment: 0,0:48:00.00,0:48:10.00"));

    QByteArray ssa = source;
    ssa.replace("v4.00+", "v4.00").replace("Format: Layer,", "Format: Marked,").replace("Dialogue: 0,", "Dialogue: Marked=0,");
    QCOMPARE(SubtitleDocument::inspect(ssa, 10).extension, u"ssa"_s);
}

void SubtitleDocumentTest::rejectsInvalid_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::newRow("plain-text") << QByteArray("This is not a caption file.\n");
    QTest::newRow("playlist") << QByteArray("#EXTM3U\n#EXTINF:12,\nhttps://example.org/video.ts\n");
    QTest::newRow("html") << QByteArray("<!doctype html><html><body>") + srt("hello") + "</body></html>";
    QTest::newRow("embedded-html") << srt("<script src=\"https://example.org/example\"></script>");
    QTest::newRow("binary") << srt(QByteArray("some\x00 text", 10));
    QTest::newRow("invalid-utf8-bom") << QByteArray("\xef\xbb\xbf") + srt("\xff\xfc");
    QTest::newRow("probably-a-zip") << QByteArray::fromHex("504b0304140000000800");
    QTest::newRow("too-large") << QByteArray(4 * 1024 * 1024 + 1, 'a');
    QTest::newRow("no-dialogue") << QByteArray(AssHeader) + "[V4+ Styles]\n";
    QTest::newRow("invalid-ass-field-layout") << QByteArray("[Script Info]\n[Events]\nFormat: Layer, Start, Text\n"
        "Dialogue: 0,0:00:01.00,Hello\n");
    QTest::newRow("cue-in-a-comment") << QByteArray("WEBVTT\n\nNOTE Example\n00:01.000 --> 00:02.000\nHi.\n");
    QTest::newRow("empty-srt-payload") << srt("  ");
    QTest::newRow("backwards") << QByteArray("1\n00:00:09,500 --> 00:00:02,000\nHello.\n");
    QTest::newRow("past-video") << QByteArray("1\n00:10:09,500 --> 00:11:02,000\nHello.\n");
    QTest::newRow("past-video-without-separator") << QByteArray("1\n00:00:01,000 --> 00:00:02,000\nHello.\n"
        "2\n00:10:09,500 --> 00:11:02,000\nGoodbye.\n");
    QTest::newRow("invalid-clock") << QByteArray("1\n00:00:01,000 --> 00:00:65,000\nHello.\n");
}

void SubtitleDocumentTest::rejectsInvalid()
{
    QFETCH(QByteArray, data);
    const auto result = SubtitleDocument::inspect(data, 60);
    QVERIFY(result.utf8.isEmpty());
    QVERIFY(result.extension.isEmpty());
    QCOMPARE(result.cues, 0);
}

void SubtitleDocumentTest::nearSizeLimit()
{
    // Unclosed markup delimiters used to make a naive scan repeatedly traverse the remaining line.
    const QByteArray data = srt(QByteArray(4 * 1024 * 1024 - 128, '<'));
    const auto result = SubtitleDocument::inspect(data, 5);
    QCOMPARE(result.cues, 1);
    QVERIFY(result.utf8.size() <= 4 * 1024 * 1024);
}

QTEST_GUILESS_MAIN(SubtitleDocumentTest)
#include "SubtitleDocument.moc"
