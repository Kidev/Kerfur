// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "feedstream.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Kerfur;

namespace {

constexpr int pictureWidth{64};
constexpr int pictureHeight{48};
constexpr qint64 pictureBytes{qint64{pictureWidth} * pictureHeight * StreamFormat::bytesPerPixel};
const QString address{QStringLiteral("rtsp://kerfur:secret@127.0.0.1:8554/kerfur")};

/// Stands in for ffmpeg: writes its arguments down, then copies the picture
/// from its standard input and the sound from the descriptor named by its
/// second `pipe:` input into files beside it. It runs in bash, because a
/// POSIX shell need not duplicate a descriptor above 9. Ordinary literals,
/// because moc reads a line that starts with `#` inside a raw string as a
/// directive.
constexpr char fakeEncoder[]{
    "#!/usr/bin/env bash\n"
    "dir=\"$KERFUR_FAKE_ENCODER_DIR\"\n"
    "printf '%s\\n' \"$@\" > \"$dir/arguments.part\" && mv \"$dir/arguments.part\" \"$dir/arguments\"\n"
    "sound=\"\"\n"
    "for argument in \"$@\"; do\n"
    "    case \"$argument\" in\n"
    "        pipe:0) ;;\n"
    "        pipe:*) sound=\"${argument#pipe:}\" ;;\n"
    "    esac\n"
    "done\n"
    "if [ -n \"$sound\" ]; then\n"
    "    cat <&\"$sound\" >> \"$dir/sound\" &\n"
    "fi\n"
    "cat >> \"$dir/picture\"\n"
    "wait\n"};

/// An ffmpeg that cannot reach its server.
constexpr char refusedEncoder[]{
    "#!/bin/sh\n"
    "echo \"rtsp://kerfur:secret@127.0.0.1:8554/kerfur: Connection refused\" >&2\n"
    "exit 1\n"};

QString writeScript(const QTemporaryDir &directory, const QString &name, const char *text)
{
    const QString path{directory.filePath(name)};
    QFile file{path};
    if (!file.open(QIODevice::WriteOnly)) {
        return {};
    }
    file.write(text);
    file.close();
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

QImage picture(Qt::GlobalColor colour)
{
    QImage image{QSize{pictureWidth, pictureHeight}, QImage::Format_RGB888};
    image.fill(colour);
    return image;
}

qint64 sizeOf(const QString &path)
{
    return QFile{path}.size();
}

} // namespace

/// The stream to a media server, run against a stand-in encoder: when it
/// starts and refuses to, what it is fed, and how it stops and starts again.
class TestFeedStream : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void offUntilAskedFor();
    void addressIsNeededToStart();
    void encoderIsNeededToStart();
    void waitsForTheCameraOnceAskedFor();

    void pictureAndSoundReachTheEncoder();
    void silentCameraIsStreamedBlack();
    void stoppingEndsTheEncoder();
    void encoderThatEndsIsStartedAgain();
    void passwordStaysOutOfEveryReport();
    void settingsPersist();

private:
    /// Feeds pictures (and silence-free sound) to `stream` for `ms`
    /// milliseconds, at the rate the stream asks for them.
    void feed(FeedStream &stream, int ms, Qt::GlobalColor colour);

    QTemporaryDir m_directory;
    QString m_encoder;
    QString m_refused;
};

void TestFeedStream::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("kidev"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_feedstream"));
    QVERIFY(m_directory.isValid());
    m_encoder = writeScript(m_directory, QStringLiteral("fake-ffmpeg"), fakeEncoder);
    m_refused = writeScript(m_directory, QStringLiteral("refused-ffmpeg"), refusedEncoder);
    QVERIFY(!m_encoder.isEmpty());
    QVERIFY(!m_refused.isEmpty());
    qputenv("KERFUR_FAKE_ENCODER_DIR", m_directory.path().toLocal8Bit());
}

void TestFeedStream::init()
{
    QSettings settings;
    settings.remove(QStringLiteral("Stream"));
    settings.setValue(QStringLiteral("Stream/encoder"), m_encoder);
    for (const char *name : {"arguments", "picture", "sound"}) {
        QFile::remove(m_directory.filePath(QString::fromLatin1(name)));
    }
}

void TestFeedStream::feed(FeedStream &stream, int ms, Qt::GlobalColor colour)
{
    const QImage image{picture(colour)};
    QList<float> sound;
    sound.fill(0.25F, StreamFormat::sampleRate / 100);
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        if (stream.wantsFrame()) {
            stream.pushFrame(image);
        }
        if (stream.wantsAudio()) {
            stream.pushAudio(sound.constData(), sound.size());
        }
        QTest::qWait(10);
    }
}

void TestFeedStream::offUntilAskedFor()
{
    const FeedStream stream{nullptr};
    QVERIFY(stream.available());
    QVERIFY(!stream.enabled());
    QCOMPARE(stream.state(), FeedStream::State::Off);
    QVERIFY(!stream.wantsFrame());
    QVERIFY(!stream.wantsAudio());
    QVERIFY(!stream.wantsOverlay());
}

void TestFeedStream::addressIsNeededToStart()
{
    FeedStream stream{nullptr};
    QVERIFY(!stream.startProblem().isEmpty());
    stream.setEnabled(true);
    QCOMPARE(stream.state(), FeedStream::State::Failed);
    QVERIFY(!stream.errorString().isEmpty());
    QVERIFY(!stream.wantsFrame());

    stream.setAddress(address);
    QCOMPARE(stream.startProblem(), QString{});
    QCOMPARE(stream.state(), FeedStream::State::Waiting);
    QVERIFY(stream.wantsFrame());
}

void TestFeedStream::encoderIsNeededToStart()
{
    QSettings{}.setValue(QStringLiteral("Stream/encoder"), m_directory.filePath(QStringLiteral("none")));
    FeedStream stream{nullptr};
    stream.setAddress(address);
    QVERIFY(stream.encoderProgram().isEmpty());
    QVERIFY(!stream.startProblem().isEmpty());
    stream.setEnabled(true);
    QCOMPARE(stream.state(), FeedStream::State::Failed);

    QSettings{}.setValue(QStringLiteral("Stream/encoder"), m_encoder);
    QCOMPARE(stream.encoderProgram(), m_encoder);
    QCOMPARE(stream.startProblem(), QString{});
}

void TestFeedStream::waitsForTheCameraOnceAskedFor()
{
    FeedStream stream{nullptr};
    stream.setAddress(address);
    stream.setEnabled(true);
    QTest::qWait(300);
    QCOMPARE(stream.state(), FeedStream::State::Waiting);
    QVERIFY(!QFile::exists(m_directory.filePath(QStringLiteral("arguments"))));

    stream.pushFrame(picture(Qt::red));
    QTRY_COMPARE(stream.state(), FeedStream::State::Starting);
    QCOMPARE(stream.outputResolution(), QStringLiteral("64x48"));
}

void TestFeedStream::pictureAndSoundReachTheEncoder()
{
    FeedStream stream{nullptr};
    stream.setAddress(address);
    stream.setFrameRate(10);
    stream.setEnabled(true);
    feed(stream, 200, Qt::red);
    QTRY_COMPARE(stream.state(), FeedStream::State::Starting);
    QElapsedTimer running;
    running.start();
    feed(stream, 3500, Qt::red);
    QCOMPARE(stream.state(), FeedStream::State::Live);
    stream.setEnabled(false);
    const double seconds{static_cast<double>(running.elapsed()) / 1000.0};
    QTRY_COMPARE(stream.state(), FeedStream::State::Off);

    const QString picturePath{m_directory.filePath(QStringLiteral("picture"))};
    const QString soundPath{m_directory.filePath(QStringLiteral("sound"))};
    QTRY_VERIFY(sizeOf(picturePath) > 0);

    QFile arguments{m_directory.filePath(QStringLiteral("arguments"))};
    QVERIFY(arguments.open(QIODevice::ReadOnly));
    const QStringList lines{QString::fromUtf8(arguments.readAll()).split(u'\n', Qt::SkipEmptyParts)};
    QCOMPARE(lines.at(lines.indexOf(QStringLiteral("-video_size")) + 1), QStringLiteral("64x48"));
    QCOMPARE(lines.at(lines.indexOf(QStringLiteral("-framerate")) + 1), QStringLiteral("10"));
    QVERIFY(lines.contains(QStringLiteral("pipe:0")));
    QCOMPARE(lines.filter(QStringLiteral("pipe:")).size(), 2);
    QCOMPARE(lines.last(), address);

    // Whole frames at the rate asked for, give or take the start and the end.
    const qint64 pictureSize{sizeOf(picturePath)};
    QCOMPARE(pictureSize % pictureBytes, qint64{0});
    const double frames{static_cast<double>(pictureSize / pictureBytes)};
    QVERIFY2(frames > 0.7 * 10 * seconds && frames < 1.3 * 10 * seconds + 2,
             qPrintable(QStringLiteral("%1 frames in %2 s").arg(frames).arg(seconds)));
    QFile written{picturePath};
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QByteArray first{written.read(StreamFormat::bytesPerPixel)};
    QCOMPARE(static_cast<uchar>(first.at(0)), uchar{255});
    QCOMPARE(static_cast<uchar>(first.at(1)), uchar{0});
    QCOMPARE(static_cast<uchar>(first.at(2)), uchar{0});

    // The sound, at 16 kHz on the same clock.
    QTRY_VERIFY(sizeOf(soundPath) > 0);
    const qint64 soundSize{sizeOf(soundPath)};
    QCOMPARE(soundSize % StreamFormat::bytesPerSample, qint64{0});
    const double samples{static_cast<double>(soundSize / StreamFormat::bytesPerSample)};
    const double perSecond{StreamFormat::sampleRate * seconds};
    QVERIFY2(samples > 0.7 * perSecond && samples < 1.3 * perSecond + StreamFormat::sampleRate / 5,
             qPrintable(QStringLiteral("%1 samples in %2 s").arg(samples).arg(seconds)));
}

void TestFeedStream::silentCameraIsStreamedBlack()
{
    FeedStream stream{nullptr};
    stream.setAddress(address);
    stream.setAudio(false);
    stream.setEnabled(true);
    feed(stream, 800, Qt::red);
    QTRY_COMPARE(stream.state(), FeedStream::State::Starting);
    // No picture for longer than the camera may be silent.
    QTest::qWait(FeedStream::pictureTimeoutMs + 800);
    stream.setEnabled(false);
    QTRY_COMPARE(stream.state(), FeedStream::State::Off);

    QFile written{m_directory.filePath(QStringLiteral("picture"))};
    QTRY_VERIFY(written.size() >= 2 * pictureBytes);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QByteArray first{written.read(pictureBytes)};
    QCOMPARE(static_cast<uchar>(first.at(0)), uchar{255});
    QVERIFY(written.seek(written.size() - pictureBytes));
    const QByteArray last{written.read(pictureBytes)};
    QCOMPARE(static_cast<uchar>(last.at(0)), uchar{0});
    QCOMPARE(static_cast<uchar>(last.at(1)), uchar{0});
    QCOMPARE(static_cast<uchar>(last.at(2)), uchar{0});
    QVERIFY(!QFile::exists(m_directory.filePath(QStringLiteral("sound"))));
}

void TestFeedStream::stoppingEndsTheEncoder()
{
    FeedStream stream{nullptr};
    stream.setAddress(address);
    stream.setEnabled(true);
    feed(stream, 1000, Qt::green);
    stream.setEnabled(false);
    QTRY_COMPARE(stream.state(), FeedStream::State::Off);
    QVERIFY(!stream.wantsFrame());
    QVERIFY(!stream.wantsAudio());

    const QString picturePath{m_directory.filePath(QStringLiteral("picture"))};
    QTRY_VERIFY(sizeOf(picturePath) > 0);
    QTest::qWait(300);
    const qint64 stopped{sizeOf(picturePath)};
    QTest::qWait(700);
    QCOMPARE(sizeOf(picturePath), stopped);
}

void TestFeedStream::encoderThatEndsIsStartedAgain()
{
    QSettings{}.setValue(QStringLiteral("Stream/encoder"), m_refused);
    FeedStream stream{nullptr};
    stream.setAddress(address);
    stream.setEnabled(true);
    stream.pushFrame(picture(Qt::red));
    QTRY_COMPARE(stream.state(), FeedStream::State::Retrying);
    QVERIFY(stream.errorString().contains(QStringLiteral("Connection refused")));
    QVERIFY(stream.status().contains(QStringLiteral("Connection refused")));

    // Started again after the first pause, and refused again.
    QSignalSpy states{&stream, &FeedStream::stateChanged};
    QTRY_VERIFY_WITH_TIMEOUT(states.count() >= 2, FeedStream::firstRetryMs + 2000);
    QCOMPARE(stream.state(), FeedStream::State::Retrying);
}

void TestFeedStream::passwordStaysOutOfEveryReport()
{
    QSettings{}.setValue(QStringLiteral("Stream/encoder"), m_refused);
    FeedStream stream{nullptr};
    stream.setAddress(address);
    stream.setEnabled(true);
    stream.pushFrame(picture(Qt::red));
    QTRY_COMPARE(stream.state(), FeedStream::State::Retrying);
    QVERIFY(!stream.errorString().contains(QStringLiteral("secret")));
    QVERIFY(!stream.status().contains(QStringLiteral("secret")));
    QVERIFY(!stream.describe().join(u'\n').contains(QStringLiteral("secret")));
    QVERIFY(stream.describe().join(u'\n').contains(QStringLiteral("127.0.0.1:8554/kerfur")));
}

void TestFeedStream::settingsPersist()
{
    {
        FeedStream stream{nullptr};
        stream.setAddress(address);
        stream.setOverlay(true);
        stream.setAudio(false);
        stream.setFrameRate(25);
        stream.setMaxSide(640);
        stream.setFrameRate(1000);
    }
    const FeedStream reopened{nullptr};
    QCOMPARE(reopened.address(), address);
    QVERIFY(reopened.overlay());
    QVERIFY(!reopened.audio());
    QCOMPARE(reopened.frameRate(), StreamFormat::maximumFrameRate);
    QCOMPARE(reopened.maxSide(), 640);
    QVERIFY(!reopened.enabled());
}

QTEST_GUILESS_MAIN(TestFeedStream)

#include "tst_feedstream.moc"
