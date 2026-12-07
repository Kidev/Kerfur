// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "streamformat.h"

#include <QTest>
#include <QtEndian>

#include <array>

using namespace Kerfur;

namespace {

/// The value at `index` of what `take` returned.
qint16 sampleAt(const QByteArray &bytes, qsizetype index)
{
    return qFromLittleEndian<qint16>(bytes.constData() + index * StreamFormat::bytesPerSample);
}

/// The argument after `option`, or an empty string.
QString valueOf(const QStringList &arguments, const QString &option)
{
    const qsizetype at{arguments.indexOf(option)};
    return at >= 0 && at + 1 < arguments.size() ? arguments.at(at + 1) : QString{};
}

} // namespace

/// How the camera and the microphone are put into a stream: which addresses
/// are accepted, what the encoder is told, how big the picture is, and how
/// the sound keeps to the picture's clock.
class TestStreamFormat : public QObject
{
    Q_OBJECT

public:
    /// The overlay draws text, which needs a font database, which needs a
    /// platform. The offscreen one needs no display.
    static void initMain() { qputenv("QT_QPA_PLATFORM", "offscreen"); }

private slots:
    void eachSchemeIsAccepted_data();
    void eachSchemeIsAccepted();
    void badAddressesAreRefused_data();
    void badAddressesAreRefused();
    void displayedAddressHasNoPassword();

    void outputIsReducedAndNeverEnlarged_data();
    void outputIsReducedAndNeverEnlarged();
    void argumentsDescribeTheRawInput();
    void soundIsAnInputOnlyWhenAsked();
    void muxerFollowsTheScheme_data();
    void muxerFollowsTheScheme();

    void unitsDueCountWholeUnits();
    void unitsDueSurviveADayOfStream();

    void frameIsLetterboxedOnBlack();
    void missingCameraIsBlack();
    void overlayIsDrawnUnmirroredWhereItSays();

    void takeHandsOutExactlyWhatIsAsked();
    void soundTooFarBehindIsDropped();
    void samplesAreClampedAndScaled();
    void waitingSoundIsBoundedWithoutATake();
};

void TestStreamFormat::eachSchemeIsAccepted_data()
{
    QTest::addColumn<QString>("address");
    QTest::newRow("rtsp") << QStringLiteral("rtsp://frigate.local:8554/kerfur");
    QTest::newRow("rtsp with login") << QStringLiteral("rtsp://kerfur:secret@192.168.1.20:8554/kerfur");
    QTest::newRow("rtsps") << QStringLiteral("rtsps://frigate:8322/kerfur");
    QTest::newRow("rtmp") << QStringLiteral("rtmp://frigate/live/kerfur");
    QTest::newRow("rtmps") << QStringLiteral("rtmps://frigate/live/kerfur");
    QTest::newRow("srt") << QStringLiteral("srt://frigate:8890?streamid=publish:kerfur");
    QTest::newRow("upper case scheme") << QStringLiteral("RTSP://frigate/kerfur");
}

void TestStreamFormat::eachSchemeIsAccepted()
{
    QFETCH(QString, address);
    QCOMPARE(StreamFormat::addressProblem(address), QString{});
}

void TestStreamFormat::badAddressesAreRefused_data()
{
    QTest::addColumn<QString>("address");
    QTest::newRow("empty") << QString{};
    QTest::newRow("blank") << QStringLiteral("   ");
    QTest::newRow("padded") << QStringLiteral(" rtsp://frigate/kerfur");
    QTest::newRow("inner space") << QStringLiteral("rtsp://frigate/ker fur");
    QTest::newRow("http") << QStringLiteral("http://frigate/kerfur");
    QTest::newRow("file") << QStringLiteral("file:///tmp/out.mp4");
    QTest::newRow("plain path") << QStringLiteral("/tmp/out.mp4");
    QTest::newRow("no host") << QStringLiteral("rtsp:///kerfur");
    QTest::newRow("not a url") << QStringLiteral("rtsp://[::1");
}

void TestStreamFormat::badAddressesAreRefused()
{
    QFETCH(QString, address);
    QVERIFY(!StreamFormat::addressProblem(address).isEmpty());
}

void TestStreamFormat::displayedAddressHasNoPassword()
{
    const QString shown{
        StreamFormat::displayAddress(QStringLiteral("rtsp://kerfur:secret@frigate:8554/kerfur"))};
    QVERIFY(!shown.contains(QStringLiteral("secret")));
    QVERIFY(shown.contains(QStringLiteral("frigate:8554/kerfur")));
    QCOMPARE(StreamFormat::displayAddress(QStringLiteral("rtsp://frigate/kerfur")),
             QStringLiteral("rtsp://frigate/kerfur"));
}

void TestStreamFormat::outputIsReducedAndNeverEnlarged_data()
{
    QTest::addColumn<QSize>("frame");
    QTest::addColumn<int>("maxSide");
    QTest::addColumn<QSize>("expected");
    QTest::newRow("reduced") << QSize{1920, 1080} << 1280 << QSize{1280, 720};
    QTest::newRow("portrait") << QSize{1080, 1920} << 1280 << QSize{720, 1280};
    QTest::newRow("smaller kept") << QSize{640, 480} << 1280 << QSize{640, 480};
    QTest::newRow("odd made even") << QSize{1279, 719} << 1920 << QSize{1278, 718};
    QTest::newRow("bound below") << QSize{4608, 2592} << 10 << QSize{320, 180};
    QTest::newRow("bound above") << QSize{4608, 2592} << 9000 << QSize{1920, 1080};
    QTest::newRow("empty") << QSize{} << 1280 << QSize{};
}

void TestStreamFormat::outputIsReducedAndNeverEnlarged()
{
    QFETCH(QSize, frame);
    QFETCH(int, maxSide);
    QFETCH(QSize, expected);
    QCOMPARE(StreamFormat::outputSize(frame, maxSide), expected);
}

void TestStreamFormat::argumentsDescribeTheRawInput()
{
    const QString address{QStringLiteral("rtsp://frigate:8554/kerfur")};
    const QStringList arguments{
        StreamFormat::encoderArguments(address, QSize{1280, 720}, 10, false, -1)};
    QCOMPARE(valueOf(arguments, QStringLiteral("-pix_fmt")), QStringLiteral("rgb0"));
    QCOMPARE(valueOf(arguments, QStringLiteral("-video_size")), QStringLiteral("1280x720"));
    QCOMPARE(valueOf(arguments, QStringLiteral("-framerate")), QStringLiteral("10"));
    QCOMPARE(valueOf(arguments, QStringLiteral("-i")), QStringLiteral("pipe:0"));
    QCOMPARE(valueOf(arguments, QStringLiteral("-g")), QStringLiteral("20"));
    QCOMPARE(valueOf(arguments, QStringLiteral("-c:v")), QStringLiteral("libx264"));
    QCOMPARE(arguments.last(), address);
}

void TestStreamFormat::soundIsAnInputOnlyWhenAsked()
{
    const QString address{QStringLiteral("rtsp://frigate:8554/kerfur")};
    const QStringList withSound{
        StreamFormat::encoderArguments(address, QSize{640, 480}, 5, true, 7)};
    QVERIFY(withSound.contains(QStringLiteral("pipe:7")));
    QVERIFY(withSound.contains(QStringLiteral("1:a:0")));
    QCOMPARE(valueOf(withSound, QStringLiteral("-ar")), QStringLiteral("16000"));
    QCOMPARE(valueOf(withSound, QStringLiteral("-c:a")), QStringLiteral("aac"));

    const QStringList silent{StreamFormat::encoderArguments(address, QSize{640, 480}, 5, false, 7)};
    QVERIFY(!silent.contains(QStringLiteral("pipe:7")));
    QVERIFY(!silent.contains(QStringLiteral("1:a:0")));
    QVERIFY(!silent.contains(QStringLiteral("-c:a")));
}

void TestStreamFormat::muxerFollowsTheScheme_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<QString>("muxer");
    QTest::newRow("rtsp") << QStringLiteral("rtsp://frigate/kerfur") << QStringLiteral("rtsp");
    QTest::newRow("rtsps") << QStringLiteral("rtsps://frigate/kerfur") << QStringLiteral("rtsp");
    QTest::newRow("rtmp") << QStringLiteral("rtmp://frigate/live/kerfur") << QStringLiteral("flv");
    QTest::newRow("srt") << QStringLiteral("srt://frigate:8890") << QStringLiteral("mpegts");
}

void TestStreamFormat::muxerFollowsTheScheme()
{
    QFETCH(QString, address);
    QFETCH(QString, muxer);
    const QStringList arguments{
        StreamFormat::encoderArguments(address, QSize{640, 480}, 10, false, -1)};
    // The output format is the last -f, just before the address.
    QCOMPARE(arguments.at(arguments.lastIndexOf(QStringLiteral("-f")) + 1), muxer);
    QCOMPARE(arguments.last(), address);
}

void TestStreamFormat::unitsDueCountWholeUnits()
{
    QCOMPARE(StreamFormat::unitsDue(0, 10), qint64{0});
    QCOMPARE(StreamFormat::unitsDue(-5, 10), qint64{0});
    QCOMPARE(StreamFormat::unitsDue(99'999'999, 10), qint64{0});
    QCOMPARE(StreamFormat::unitsDue(100'000'000, 10), qint64{1});
    QCOMPARE(StreamFormat::unitsDue(1'000'000'000, 10), qint64{10});
    QCOMPARE(StreamFormat::unitsDue(1'500'000'000, 16000), qint64{24000});
}

void TestStreamFormat::unitsDueSurviveADayOfStream()
{
    constexpr qint64 day{86'400LL * 1'000'000'000LL};
    QCOMPARE(StreamFormat::unitsDue(day, 16000), qint64{86'400LL * 16000});
    QCOMPARE(StreamFormat::unitsDue(day + 62'500, 16000), qint64{86'400LL * 16000 + 1});
}

void TestStreamFormat::frameIsLetterboxedOnBlack()
{
    QImage camera{QSize{100, 50}, QImage::Format_RGB888};
    camera.fill(Qt::red);
    const QImage frame{StreamFormat::composeFrame(camera, QSize{100, 100}, nullptr)};
    QCOMPARE(frame.size(), QSize(100, 100));
    QCOMPARE(frame.format(), QImage::Format_RGBX8888);
    QCOMPARE(frame.sizeInBytes(), qsizetype{100 * 100 * StreamFormat::bytesPerPixel});
    QCOMPARE(frame.pixelColor(50, 5), QColor{Qt::black});
    QCOMPARE(frame.pixelColor(50, 50), QColor{Qt::red});
    QCOMPARE(frame.pixelColor(50, 95), QColor{Qt::black});

    const QImage filled{StreamFormat::composeFrame(camera, QSize{50, 25}, nullptr)};
    QCOMPARE(filled.format(), QImage::Format_RGBX8888);
    QCOMPARE(filled.pixelColor(0, 0), QColor{Qt::red});
}

void TestStreamFormat::missingCameraIsBlack()
{
    const QImage frame{StreamFormat::composeFrame(QImage{}, QSize{64, 48}, nullptr)};
    QCOMPARE(frame.size(), QSize(64, 48));
    QCOMPARE(frame.format(), QImage::Format_RGBX8888);
    QCOMPARE(frame.pixelColor(32, 24), QColor{Qt::black});
    QVERIFY(StreamFormat::composeFrame(QImage{}, QSize{}, nullptr).isNull());
}

void TestStreamFormat::overlayIsDrawnUnmirroredWhereItSays()
{
    QImage camera{QSize{400, 200}, QImage::Format_RGB888};
    camera.fill(Qt::black);
    StreamOverlay overlay;
    overlay.boxes.append(StreamOverlay::Box{QRectF{0.1, 0.25, 0.2, 0.5}, Qt::green, QStringLiteral("kidev")});
    overlay.lines.append(StreamOverlay::Line{QPointF{0.6, 0.5}, QPointF{0.9, 0.5}, Qt::blue});

    const QImage frame{StreamFormat::composeFrame(camera, QSize{400, 200}, &overlay)};
    // The left edge of the box, half way down it.
    QCOMPARE(frame.pixelColor(40, 100).green(), 255);
    // Inside the box, nothing.
    QCOMPARE(frame.pixelColor(80, 100), QColor{Qt::black});
    // On the line.
    QCOMPARE(frame.pixelColor(300, 100).blue(), 255);
    // The label, above the box (whose top edge is rows 49 to 51), has a dark
    // background with text over it.
    bool labelled{false};
    for (int x{40}; x < 120 && !labelled; ++x) {
        for (int y{30}; y < 47 && !labelled; ++y) {
            labelled = frame.pixelColor(x, y).green() > 128;
        }
    }
    QVERIFY(labelled);

    const QImage plain{StreamFormat::composeFrame(camera, QSize{400, 200}, nullptr)};
    QCOMPARE(plain.pixelColor(40, 100), QColor{Qt::black});
}

void TestStreamFormat::takeHandsOutExactlyWhatIsAsked()
{
    StreamAudioBuffer buffer{1000};
    const std::array<float, 3> samples{0.5F, -0.5F, 0.25F};
    buffer.append(samples.data(), samples.size());
    QCOMPARE(buffer.waiting(), qsizetype{3});

    const QByteArray bytes{buffer.take(5)};
    QCOMPARE(bytes.size(), qsizetype{5 * StreamFormat::bytesPerSample});
    QCOMPARE(sampleAt(bytes, 0), qint16{16384});
    QCOMPARE(sampleAt(bytes, 1), qint16{-16384});
    QCOMPARE(sampleAt(bytes, 2), qint16{8192});
    // Silence where the microphone sent nothing.
    QCOMPARE(sampleAt(bytes, 3), qint16{0});
    QCOMPARE(sampleAt(bytes, 4), qint16{0});
    QCOMPARE(buffer.waiting(), qsizetype{0});
    QVERIFY(buffer.take(0).isEmpty());
}

void TestStreamFormat::soundTooFarBehindIsDropped()
{
    StreamAudioBuffer buffer{4};
    std::array<float, 10> samples{};
    for (qsizetype index{0}; index < 10; ++index) {
        samples.at(static_cast<std::size_t>(index)) = static_cast<float>(index) / 32767.0F;
    }
    buffer.append(samples.data(), samples.size());

    // Two taken, so at most four may be left waiting: the oldest four go.
    const QByteArray bytes{buffer.take(2)};
    QCOMPARE(sampleAt(bytes, 0), qint16{4});
    QCOMPARE(sampleAt(bytes, 1), qint16{5});
    QCOMPARE(buffer.waiting(), qsizetype{4});

    buffer.skip(3);
    QCOMPARE(buffer.waiting(), qsizetype{1});
    buffer.skip(100);
    QCOMPARE(buffer.waiting(), qsizetype{0});
}

void TestStreamFormat::samplesAreClampedAndScaled()
{
    StreamAudioBuffer buffer{100};
    const std::array<float, 4> samples{1.0F, -1.0F, 2.0F, -3.0F};
    buffer.append(samples.data(), samples.size());
    const QByteArray bytes{buffer.take(4)};
    QCOMPARE(sampleAt(bytes, 0), qint16{32767});
    QCOMPARE(sampleAt(bytes, 1), qint16{-32767});
    QCOMPARE(sampleAt(bytes, 2), qint16{32767});
    QCOMPARE(sampleAt(bytes, 3), qint16{-32767});
}

void TestStreamFormat::waitingSoundIsBoundedWithoutATake()
{
    StreamAudioBuffer buffer{100};
    QList<float> second;
    second.fill(0.1F, StreamFormat::sampleRate);
    for (int round{0}; round < 5; ++round) {
        buffer.append(second.constData(), second.size());
    }
    QCOMPARE(buffer.waiting(), qsizetype{100 + StreamFormat::sampleRate});
    buffer.clear();
    QCOMPARE(buffer.waiting(), qsizetype{0});
}

QTEST_MAIN(TestStreamFormat)

#include "tst_streamformat.moc"
