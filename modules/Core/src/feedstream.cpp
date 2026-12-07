// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "feedstream.h"

#include "session.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJSEngine>
#include <QLoggingCategory>
#include <QMutex>
#include <QMutexLocker>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>

#if defined(Q_OS_LINUX)
#include <QProcess>

#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace Kerfur {

namespace {

Q_LOGGING_CATEGORY(streamLog, "kerfur.core.feedstream")

#if defined(Q_OS_LINUX)
constexpr qint64 nanosecondsPerMillisecond{1'000'000};
/// Sound the encoder has not taken yet, past which more is dropped.
constexpr qsizetype maximumPendingAudioBytes{StreamFormat::sampleRate *
                                             StreamFormat::bytesPerSample / 2};
/// The longest line of the encoder's errors that is kept.
constexpr qsizetype maximumErrorLength{300};
#endif

QString key(QLatin1StringView name)
{
    return u"Stream/"_s + name;
}

} // namespace

struct FeedStream::Shared
{
    QMutex mutex;
    /// Started once and only read after, from both threads.
    QElapsedTimer clock;
    QImage frame;
    quint64 frameSerial{0};
    /// When `frame` arrived, on `clock`, or -1.
    qint64 frameAtMs{-1};
    StreamOverlay overlay;
    quint64 overlaySerial{0};
    StreamAudioBuffer audio{static_cast<qsizetype>(FeedStream::maximumAudioLagMs) *
                            StreamFormat::sampleRate / 1000};
};

#if defined(Q_OS_LINUX)

/// Runs ffmpeg and feeds it, on the stream's own thread.
///
/// The picture and the sound are written at a constant rate on one clock, so
/// they stay together whatever rate the camera and the microphone deliver
/// at: the newest picture is repeated or skipped to fill each frame, and the
/// sound is padded with silence or trimmed to fill each stretch.
///
/// The sound always goes out on time: ffmpeg opens its inputs one after the
/// other, and one that waits for sound must never wait behind a picture that
/// waits for it. A picture the encoder has no room for waits instead, and
/// the frames it missed go out from the newest picture once there is room,
/// so the picture keeps time with the sound. An encoder that falls
/// `stallTimeoutMs` behind is started again.
class StreamEncoder : public QObject
{
public:
    struct Config
    {
        QString program;
        QString address;
        int frameRate{StreamFormat::defaultFrameRate};
        int maxSide{StreamFormat::defaultMaxSide};
        bool audio{true};
        bool overlay{false};
    };

    StreamEncoder(FeedStream::Shared *shared, FeedStream *owner);
    ~StreamEncoder() override;

    /// Starts the encoder with `config`, ending any running one first.
    void configure(quint64 generation, const Config &config);
    void setOverlay(bool overlay);
    /// Ends the encoder and reports the stream off.
    void stop(quint64 generation);
    /// Ends the encoder and every timer, without a report: the thread is
    /// about to end.
    void shutDown();

private:
    void tryLaunch();
    void tick();
    void refreshPicture();
    void sendAudio(const QByteArray &bytes);
    void flushAudio();
    void readErrors();
    /// The running encoder ended, or has to: it starts again after a pause.
    void encoderEnded(const QString &error);
    void halt();
    void report(FeedStream::State state, const QString &error = {}, int retryMs = 0);

    FeedStream::Shared *m_shared{nullptr};
    FeedStream *m_owner{nullptr};
    quint64 m_generation{0};
    Config m_config;
    bool m_wanted{false};
    FeedStream::State m_reported{FeedStream::State::Off};

    QProcess *m_process{nullptr};
    /// Kerfur's end of the socket the sound goes through, or -1.
    int m_audioSocket{-1};
    QByteArray m_pendingAudio;
    QString m_lastError;

    QTimer m_tick{this};
    QTimer m_retry{this};
    int m_retryMs{FeedStream::firstRetryMs};

    QElapsedTimer m_clock;
    qint64 m_framesWritten{0};
    qint64 m_samplesWritten{0};

    QSize m_size;
    QImage m_picture;
    quint64 m_frameSerial{0};
    quint64 m_overlaySerial{0};
    bool m_black{false};
    bool m_recompose{false};
};

StreamEncoder::StreamEncoder(FeedStream::Shared *shared, FeedStream *owner)
    : m_shared{shared}
    , m_owner{owner}
{
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QTimer::timeout, this, &StreamEncoder::tick);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &StreamEncoder::tryLaunch);
}

StreamEncoder::~StreamEncoder()
{
    halt();
}

void StreamEncoder::configure(quint64 generation, const Config &config)
{
    m_generation = generation;
    halt();
    m_retry.stop();
    m_config = config;
    m_wanted = true;
    m_retryMs = FeedStream::firstRetryMs;
    // Twice a frame, so that a frame is written close to when it is due.
    m_tick.start(std::max(5, 500 / std::max(1, m_config.frameRate)));
    tryLaunch();
}

void StreamEncoder::setOverlay(bool overlay)
{
    m_config.overlay = overlay;
    m_recompose = true;
}

void StreamEncoder::stop(quint64 generation)
{
    m_generation = generation;
    m_wanted = false;
    m_tick.stop();
    m_retry.stop();
    halt();
    report(FeedStream::State::Off);
}

void StreamEncoder::shutDown()
{
    m_wanted = false;
    m_tick.stop();
    m_retry.stop();
    halt();
}

void StreamEncoder::tryLaunch()
{
    if (!m_wanted || m_process != nullptr) {
        return;
    }
    QSize frame;
    {
        const QMutexLocker lock{&m_shared->mutex};
        frame = m_shared->frame.size();
    }
    const QSize size{StreamFormat::outputSize(frame, m_config.maxSide)};
    if (size.isEmpty()) {
        report(FeedStream::State::Waiting);
        return;
    }

    std::array<int, 2> sockets{-1, -1};
    if (m_config.audio) {
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()) != 0) {
            encoderEnded(u"cannot open a socket for the sound: %1"_s.arg(qt_error_string(errno)));
            return;
        }
        // Kerfur only writes and the encoder only reads. Kerfur's end never
        // blocks: a full socket means the encoder is behind.
        ::shutdown(sockets[0], SHUT_RD);
        ::shutdown(sockets[1], SHUT_WR);
        ::fcntl(sockets[0], F_SETFL, ::fcntl(sockets[0], F_GETFL) | O_NONBLOCK);
    }
    const int childEnd{sockets[1]};

    auto *process{new QProcess{this}};
    process->setProgram(m_config.program);
    process->setArguments(StreamFormat::encoderArguments(m_config.address,
                                                         size,
                                                         m_config.frameRate,
                                                         m_config.audio,
                                                         childEnd));
    process->setStandardOutputFile(QProcess::nullDevice());
    if (childEnd >= 0) {
        // Every other descriptor stays close-on-exec. The encoder reads the
        // sound from this one by its number (`pipe:<n>`).
        process->setChildProcessModifier([childEnd]() { ::fcntl(childEnd, F_SETFD, 0); });
    }
    connect(process, &QProcess::readyReadStandardError, this, &StreamEncoder::readErrors);
    // Handled once the signal has returned, so that the process is never
    // deleted from inside its own signal.
    connect(process,
            &QProcess::finished,
            this,
            [this, process](int code, QProcess::ExitStatus status) {
                // Its last words may still be unread.
                readErrors();
                const QString error{
                    !m_lastError.isEmpty()            ? m_lastError
                    : status == QProcess::CrashExit ? u"the encoder crashed"_s
                                                     : u"the encoder exited with status %1"_s.arg(code)};
                QMetaObject::invokeMethod(
                    this,
                    [this, process, error]() {
                        if (m_process == process) {
                            encoderEnded(error);
                        }
                    },
                    Qt::QueuedConnection);
            });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            return;
        }
        const QString why{u"cannot run %1: %2"_s.arg(m_config.program, process->errorString())};
        QMetaObject::invokeMethod(
            this,
            [this, process, why]() {
                if (m_process == process) {
                    encoderEnded(why);
                }
            },
            Qt::QueuedConnection);
    });

    m_process = process;
    m_audioSocket = sockets[0];
    m_size = size;
    m_picture = QImage{};
    m_black = false;
    m_recompose = true;
    m_pendingAudio.clear();
    m_lastError.clear();
    m_framesWritten = 0;
    m_samplesWritten = 0;
    {
        const QMutexLocker lock{&m_shared->mutex};
        m_shared->audio.clear();
    }

    qCInfo(streamLog).noquote() << "streaming" << size.width() << "x" << size.height() << "at"
                                << m_config.frameRate << "fps to"
                                << StreamFormat::displayAddress(m_config.address);
    report(FeedStream::State::Starting);
    process->start();
    m_clock.start();
    if (childEnd >= 0) {
        ::close(childEnd);
    }
}

void StreamEncoder::tick()
{
    if (!m_wanted) {
        return;
    }
    if (m_process == nullptr) {
        if (!m_retry.isActive()) {
            tryLaunch();
        }
        return;
    }
    if (m_process->state() != QProcess::Running) {
        return;
    }

    const qint64 now{m_clock.nsecsElapsed()};
    if (m_reported == FeedStream::State::Starting &&
        now >= FeedStream::liveAfterMs * nanosecondsPerMillisecond) {
        m_retryMs = FeedStream::firstRetryMs;
        report(FeedStream::State::Live);
    }

    // The sound first, whatever the picture is doing.
    flushAudio();
    if (m_config.audio) {
        const qint64 samples{StreamFormat::unitsDue(now, StreamFormat::sampleRate) -
                             m_samplesWritten};
        if (samples > 0) {
            QByteArray sound;
            {
                const QMutexLocker lock{&m_shared->mutex};
                sound = m_shared->audio.take(samples);
            }
            m_samplesWritten += samples;
            sendAudio(sound);
        }
    }

    // Frame n is due at n / rate seconds, the first one at once. At most two
    // wait unread, which bounds what a stuck encoder costs in memory.
    const qint64 rate{m_config.frameRate};
    const qint64 due{StreamFormat::unitsDue(now, rate) + 1 - m_framesWritten};
    const qint64 frameBytes{static_cast<qint64>(m_size.width()) * m_size.height() *
                            StreamFormat::bytesPerPixel};
    const qint64 room{2 - m_process->bytesToWrite() / std::max<qint64>(1, frameBytes)};
    const qint64 frames{std::min(due, room)};
    if (frames > 0) {
        refreshPicture();
        const auto *bytes{reinterpret_cast<const char *>(m_picture.constBits())};
        for (qint64 frame{0}; frame < frames; ++frame) {
            m_process->write(bytes, m_picture.sizeInBytes());
        }
        m_framesWritten += frames;
    }
    if (due - std::max<qint64>(0, frames) > rate * FeedStream::stallTimeoutMs / 1000) {
        encoderEnded(u"the encoder fell %1 s behind"_s.arg(FeedStream::stallTimeoutMs / 1000));
    }
}

void StreamEncoder::refreshPicture()
{
    QImage camera;
    StreamOverlay overlay;
    bool fresh{false};
    bool changed{false};
    {
        const QMutexLocker lock{&m_shared->mutex};
        fresh = m_shared->frameAtMs >= 0 &&
                m_shared->clock.elapsed() - m_shared->frameAtMs <= FeedStream::pictureTimeoutMs;
        changed = m_recompose || m_shared->frameSerial != m_frameSerial ||
                  (m_config.overlay && m_shared->overlaySerial != m_overlaySerial);
        if (fresh && changed) {
            camera = m_shared->frame;
            m_frameSerial = m_shared->frameSerial;
            if (m_config.overlay) {
                overlay = m_shared->overlay;
                m_overlaySerial = m_shared->overlaySerial;
            }
        }
    }
    if (fresh && changed) {
        m_picture = StreamFormat::composeFrame(camera, m_size, m_config.overlay ? &overlay : nullptr);
        m_black = false;
        m_recompose = false;
    } else if (m_picture.isNull() || (!fresh && !m_black)) {
        m_picture = StreamFormat::composeFrame(QImage{}, m_size, nullptr);
        m_black = true;
    }
}

void StreamEncoder::sendAudio(const QByteArray &bytes)
{
    if (m_audioSocket < 0) {
        return;
    }
    // An encoder that takes no sound is stuck, and falls behind on the
    // picture too. Until it is started again, what it cannot take is dropped.
    if (m_pendingAudio.size() + bytes.size() > maximumPendingAudioBytes) {
        return;
    }
    m_pendingAudio.append(bytes);
    flushAudio();
}

void StreamEncoder::flushAudio()
{
    while (m_audioSocket >= 0 && !m_pendingAudio.isEmpty()) {
        // MSG_NOSIGNAL: an encoder that died is an error here, never a
        // SIGPIPE that ends Kerfur.
        const ssize_t sent{::send(m_audioSocket,
                                  m_pendingAudio.constData(),
                                  static_cast<size_t>(m_pendingAudio.size()),
                                  MSG_DONTWAIT | MSG_NOSIGNAL)};
        if (sent > 0) {
            m_pendingAudio.remove(0, static_cast<qsizetype>(sent));
            continue;
        }
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        // The encoder closed its end. Its exit follows and restarts it.
        m_pendingAudio.clear();
        return;
    }
}

void StreamEncoder::readErrors()
{
    if (m_process == nullptr) {
        return;
    }
    const QString display{StreamFormat::displayAddress(m_config.address)};
    const QStringList lines{QString::fromUtf8(m_process->readAllStandardError())
                                .split(u'\n', Qt::SkipEmptyParts)};
    for (const QString &raw : lines) {
        QString line{raw.trimmed()};
        if (line.isEmpty()) {
            continue;
        }
        // ffmpeg names the address in its errors, password included.
        line.replace(m_config.address, display);
        if (line.size() > maximumErrorLength) {
            line = line.first(maximumErrorLength);
        }
        qCWarning(streamLog).noquote() << "encoder:" << line;
        m_lastError = line;
    }
}

void StreamEncoder::encoderEnded(const QString &error)
{
    halt();
    if (!m_wanted) {
        return;
    }
    qCWarning(streamLog).noquote() << "stream stopped:" << error << "- again in"
                                   << m_retryMs / 1000.0 << "s";
    report(FeedStream::State::Retrying, error, m_retryMs);
    m_retry.start(m_retryMs);
    m_retryMs = std::min(2 * m_retryMs, FeedStream::lastRetryMs);
}

void StreamEncoder::halt()
{
    if (m_audioSocket >= 0) {
        ::close(m_audioSocket);
        m_audioSocket = -1;
    }
    m_pendingAudio.clear();
    QProcess *process{std::exchange(m_process, nullptr)};
    if (process == nullptr) {
        return;
    }
    process->disconnect(this);
    if (process->state() != QProcess::NotRunning) {
        // Asked first: with its input closed, ffmpeg writes out what it
        // holds and leaves the server cleanly.
        process->closeWriteChannel();
        if (!process->waitForFinished(1500)) {
            process->terminate();
            if (!process->waitForFinished(1000)) {
                process->kill();
                process->waitForFinished(1000);
            }
        }
    }
    delete process;
}

void StreamEncoder::report(FeedStream::State state, const QString &error, int retryMs)
{
    m_reported = state;
    QMetaObject::invokeMethod(
        m_owner,
        [owner = m_owner, generation = m_generation, state, error, size = m_size, retryMs]() {
            owner->report(generation, state, error, size, retryMs);
        },
        Qt::QueuedConnection);
}

#else

/// The stream is not built here: `available` is false and nothing is
/// started.
class StreamEncoder : public QObject
{
};

#endif

static_assert(!std::is_default_constructible_v<FeedStream>,
              "QML would construct its own FeedStream instead of calling create()");

FeedStream::FeedStream(QObject *parent)
    : QObject{parent}
    , m_shared{std::make_unique<Shared>()}
{
    m_shared->clock.start();
    m_thread.setObjectName(u"kerfur-stream"_s);

    const QSettings settings;
    m_enabled = settings.value(key("enabled"_L1), false).toBool();
    m_address = settings.value(key("address"_L1)).toString();
    m_overlay = settings.value(key("overlay"_L1), false).toBool();
    m_audio = settings.value(key("audio"_L1), true).toBool();
    m_frameRate = std::clamp(settings.value(key("frameRate"_L1), StreamFormat::defaultFrameRate).toInt(),
                             StreamFormat::minimumFrameRate,
                             StreamFormat::maximumFrameRate);
    m_maxSide = std::clamp(settings.value(key("maxSide"_L1), StreamFormat::defaultMaxSide).toInt(),
                           StreamFormat::minimumMaxSide,
                           StreamFormat::maximumMaxSide);
    apply();
}

FeedStream::~FeedStream()
{
    shutDown();
}

FeedStream &FeedStream::instance()
{
    static FeedStream stream{nullptr};
    static const bool shutDownRegistered{[]() {
        // Before the application object goes, while the encoder thread can
        // still be joined.
        qAddPostRoutine([]() { FeedStream::instance().shutDown(); });
        return true;
    }()};
    Q_UNUSED(shutDownRegistered)
    return stream;
}

FeedStream *FeedStream::create(QQmlEngine *engine, QJSEngine *scriptEngine)
{
    Q_UNUSED(engine)
    Q_UNUSED(scriptEngine)

    QJSEngine::setObjectOwnership(&instance(), QJSEngine::CppOwnership);
    return &instance();
}

bool FeedStream::available() const
{
#if defined(Q_OS_LINUX)
    return !Session::light();
#else
    return false;
#endif
}

void FeedStream::setEnabled(bool enabled)
{
    if (m_enabled == enabled) {
        return;
    }
    m_enabled = enabled;
    save();
    emit settingsChanged();
    apply();
}

void FeedStream::setAddress(const QString &address)
{
    if (m_address == address) {
        return;
    }
    m_address = address;
    save();
    emit settingsChanged();
    if (m_enabled) {
        apply();
    }
}

QString FeedStream::addressProblem() const
{
    return StreamFormat::addressProblem(m_address);
}

void FeedStream::setOverlay(bool overlay)
{
    if (m_overlay == overlay) {
        return;
    }
    m_overlay = overlay;
    save();
    emit settingsChanged();
    if (!m_overlay) {
        const QMutexLocker lock{&m_shared->mutex};
        m_shared->overlay = StreamOverlay{};
        ++m_shared->overlaySerial;
    }
#if defined(Q_OS_LINUX)
    if (m_encoder != nullptr) {
        QMetaObject::invokeMethod(
            m_encoder,
            [encoder = m_encoder, overlay]() { encoder->setOverlay(overlay); },
            Qt::QueuedConnection);
    }
#endif
}

void FeedStream::setAudio(bool audio)
{
    if (m_audio == audio) {
        return;
    }
    m_audio = audio;
    save();
    emit settingsChanged();
    if (m_enabled) {
        apply();
    }
}

void FeedStream::setFrameRate(int frameRate)
{
    const int clamped{
        std::clamp(frameRate, StreamFormat::minimumFrameRate, StreamFormat::maximumFrameRate)};
    if (m_frameRate == clamped) {
        return;
    }
    m_frameRate = clamped;
    save();
    emit settingsChanged();
    if (m_enabled) {
        apply();
    }
}

void FeedStream::setMaxSide(int maxSide)
{
    const int clamped{
        std::clamp(maxSide, StreamFormat::minimumMaxSide, StreamFormat::maximumMaxSide)};
    if (m_maxSide == clamped) {
        return;
    }
    m_maxSide = clamped;
    save();
    emit settingsChanged();
    if (m_enabled) {
        apply();
    }
}

QString FeedStream::status() const
{
    const QString address{StreamFormat::displayAddress(m_address)};
    switch (m_state) {
    case State::Off:
        return u"Off"_s;
    case State::Waiting:
        return u"Waiting for the camera"_s;
    case State::Starting:
        return u"Connecting to %1"_s.arg(address);
    case State::Live:
        return u"Sending %1 at %2 fps to %3"_s.arg(outputResolution()).arg(m_frameRate).arg(address);
    case State::Retrying:
        return u"Trying again in %1 s: %2"_s.arg(m_retryMs / 1000).arg(m_errorString);
    case State::Failed:
        return m_errorString;
    }
    return {};
}

QString FeedStream::outputResolution() const
{
    if (m_outputSize.isEmpty()) {
        return {};
    }
    return u"%1x%2"_s.arg(m_outputSize.width()).arg(m_outputSize.height());
}

QString FeedStream::startProblem() const
{
    if (!available()) {
#if defined(Q_OS_LINUX)
        return u"a light session opens no camera to stream"_s;
#else
        return u"streaming needs Kerfur on Linux"_s;
#endif
    }
    const QString address{addressProblem()};
    if (!address.isEmpty()) {
        return address;
    }
    if (encoderProgram().isEmpty()) {
        return u"ffmpeg is not installed"_s;
    }
    return {};
}

QStringList FeedStream::describe() const
{
    QString state;
    switch (m_state) {
    case State::Off:
        state = u"off"_s;
        break;
    case State::Waiting:
        state = u"waiting for the camera"_s;
        break;
    case State::Starting:
        state = u"connecting"_s;
        break;
    case State::Live:
        state = u"live"_s;
        break;
    case State::Retrying:
        state = u"trying again in %1 s"_s.arg(m_retryMs / 1000);
        break;
    case State::Failed:
        state = u"failed"_s;
        break;
    }
    QStringList lines{u"stream: "_s + state};
    if (!m_errorString.isEmpty()) {
        lines.append(u"problem: "_s + m_errorString);
    }
    lines.append(u"address: "_s +
                 (m_address.isEmpty() ? u"none"_s : StreamFormat::displayAddress(m_address)));
    const QString size{m_outputSize.isEmpty() ? u"%1 at most"_s.arg(m_maxSide) : outputResolution()};
    lines.append(u"picture: %1 at %2 fps, overlay %3"_s.arg(size)
                     .arg(m_frameRate)
                     .arg(m_overlay ? u"on"_s : u"off"_s));
    lines.append(u"sound: "_s + (m_audio ? u"on"_s : u"off"_s));
    return lines;
}

QString FeedStream::encoderProgram() const
{
    const QString configured{QSettings{}.value(key("encoder"_L1)).toString()};
    if (configured.isEmpty()) {
        return QStandardPaths::findExecutable(u"ffmpeg"_s);
    }
    if (configured.contains(u'/')) {
        const QFileInfo file{configured};
        return file.isFile() && file.isExecutable() ? file.absoluteFilePath() : QString{};
    }
    return QStandardPaths::findExecutable(configured);
}

bool FeedStream::wantsFrame() const
{
    if (!m_enabled ||
        (m_state != State::Waiting && m_state != State::Starting && m_state != State::Live)) {
        return false;
    }
    // A little early, so that a camera at an exact multiple of the rate is
    // never a frame late.
    return m_lastFrameMs < 0 ||
           m_shared->clock.elapsed() - m_lastFrameMs >= 800 / std::max(1, m_frameRate);
}

void FeedStream::pushFrame(const QImage &frame)
{
    if (frame.isNull()) {
        return;
    }
    const qint64 now{m_shared->clock.elapsed()};
    {
        const QMutexLocker lock{&m_shared->mutex};
        m_shared->frame = frame;
        ++m_shared->frameSerial;
        m_shared->frameAtMs = now;
    }
    m_lastFrameMs = now;
}

bool FeedStream::wantsOverlay() const
{
    return m_overlay && (m_state == State::Starting || m_state == State::Live);
}

void FeedStream::setOverlayMarks(const StreamOverlay &overlay)
{
    const QMutexLocker lock{&m_shared->mutex};
    m_shared->overlay = overlay;
    ++m_shared->overlaySerial;
}

bool FeedStream::wantsAudio() const
{
    return m_audio && (m_state == State::Starting || m_state == State::Live);
}

void FeedStream::pushAudio(const float *samples, qsizetype count)
{
    const QMutexLocker lock{&m_shared->mutex};
    m_shared->audio.append(samples, count);
}

void FeedStream::shutDown()
{
#if defined(Q_OS_LINUX)
    if (m_encoder != nullptr) {
        QMetaObject::invokeMethod(
            m_encoder,
            [encoder = m_encoder]() { encoder->shutDown(); },
            Qt::BlockingQueuedConnection);
    }
#endif
    if (m_thread.isRunning()) {
        m_thread.quit();
        m_thread.wait();
    }
    // Its thread has ended and its timers are stopped.
    delete std::exchange(m_encoder, nullptr);
}

void FeedStream::apply()
{
    ++m_generation;
    if (!m_enabled) {
        stopEncoder();
        setState(State::Off, {}, {}, 0);
        return;
    }
    const QString problem{startProblem()};
    if (!problem.isEmpty()) {
        stopEncoder();
        setState(State::Failed, problem, {}, 0);
        return;
    }
#if defined(Q_OS_LINUX)
    if (m_encoder == nullptr) {
        m_thread.start();
        m_encoder = new StreamEncoder{m_shared.get(), this};
        m_encoder->moveToThread(&m_thread);
    }
    const StreamEncoder::Config config{encoderProgram(),
                                       m_address,
                                       m_frameRate,
                                       m_maxSide,
                                       m_audio,
                                       m_overlay};
    QMetaObject::invokeMethod(
        m_encoder,
        [encoder = m_encoder, generation = m_generation, config]() {
            encoder->configure(generation, config);
        },
        Qt::QueuedConnection);
    // Until the encoder says otherwise, pictures are taken to size the
    // stream from.
    setState(State::Waiting, {}, {}, 0);
#endif
}

void FeedStream::stopEncoder()
{
#if defined(Q_OS_LINUX)
    if (m_encoder != nullptr) {
        QMetaObject::invokeMethod(
            m_encoder,
            [encoder = m_encoder, generation = m_generation]() { encoder->stop(generation); },
            Qt::QueuedConnection);
    }
#endif
}

void FeedStream::save() const
{
    QSettings settings;
    settings.setValue(key("enabled"_L1), m_enabled);
    settings.setValue(key("address"_L1), m_address);
    settings.setValue(key("overlay"_L1), m_overlay);
    settings.setValue(key("audio"_L1), m_audio);
    settings.setValue(key("frameRate"_L1), m_frameRate);
    settings.setValue(key("maxSide"_L1), m_maxSide);
}

void FeedStream::report(quint64 generation,
                        State state,
                        const QString &error,
                        const QSize &size,
                        int retryMs)
{
    if (generation != m_generation) {
        return;
    }
    setState(state, error, size, retryMs);
}

void FeedStream::setState(State state, const QString &error, const QSize &size, int retryMs)
{
    // A stream that runs again keeps no error from before.
    const QString shownError{state == State::Off || state == State::Starting || state == State::Live
                                 ? QString{}
                                 : error};
    const QSize shownSize{state == State::Starting || state == State::Live ? size : QSize{}};
    if (m_state == state && m_errorString == shownError && m_outputSize == shownSize &&
        m_retryMs == retryMs) {
        return;
    }
    if (state == State::Live && m_state != State::Live) {
        qCInfo(streamLog).noquote() << "stream live to" << StreamFormat::displayAddress(m_address);
    } else if (state == State::Failed && !shownError.isEmpty()) {
        qCWarning(streamLog).noquote() << "cannot stream:" << shownError;
    }
    m_state = state;
    m_errorString = shownError;
    m_outputSize = shownSize;
    m_retryMs = retryMs;
    emit stateChanged();
}

} // namespace Kerfur
