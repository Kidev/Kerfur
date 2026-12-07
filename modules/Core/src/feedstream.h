// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_FEEDSTREAM_H
#define KERFUR_FEEDSTREAM_H

#include "streamformat.h"

#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QQmlEngine;
class QJSEngine;

namespace Kerfur {

class StreamEncoder;

/// The camera picture and the microphone, encoded and published to a media
/// server, such as the go2rtc server inside Frigate.
///
/// The picture is taken from the camera as it arrives, before any model sees
/// it, unmirrored, at `frameRate` frames a second and reduced to `maxSide`.
/// With `overlay` set, the boxes, skeletons and names of the latest analysis
/// pass are drawn over it. The sound is what the microphone captures for
/// speech recognition, at 16 kHz mono, and silence while it captures nothing.
///
/// ffmpeg encodes both (H.264 and AAC) and publishes them to `address` over
/// RTSP, RTMP or SRT. It runs as a child process fed from a thread of its own:
/// the picture through its standard input, the sound through a socket. A
/// stream that stops (the server restarted, the network went away) starts
/// again on its own, after a pause that grows to half a minute.
///
/// Every setting persists in the `Stream` group of the settings file. The
/// `Stream/encoder` key, unset by default, names another ffmpeg than the one
/// on the PATH.
///
/// The stream exists on Linux only, and never in a light session. Elsewhere
/// `available` is false and nothing starts.
class FeedStream : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Stream)
    QML_SINGLETON

    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    /// Where the stream is published, such as `rtsp://frigate:8554/kerfur`.
    Q_PROPERTY(QString address READ address WRITE setAddress NOTIFY settingsChanged)
    /// Why `address` cannot be streamed to, or an empty string.
    Q_PROPERTY(QString addressProblem READ addressProblem NOTIFY settingsChanged)
    Q_PROPERTY(bool overlay READ overlay WRITE setOverlay NOTIFY settingsChanged)
    Q_PROPERTY(bool audio READ audio WRITE setAudio NOTIFY settingsChanged)
    Q_PROPERTY(int frameRate READ frameRate WRITE setFrameRate NOTIFY settingsChanged)
    Q_PROPERTY(int maxSide READ maxSide WRITE setMaxSide NOTIFY settingsChanged)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    /// The state in a few words, for a line of the panel.
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    /// What stopped the stream last, or an empty string.
    Q_PROPERTY(QString errorString READ errorString NOTIFY stateChanged)
    /// The size of the picture being sent, as `WxH`, or empty.
    Q_PROPERTY(QString outputResolution READ outputResolution NOTIFY stateChanged)

public:
    enum class State {
        /// Not asked for.
        Off,
        /// Asked for, with no camera picture yet to size the stream from.
        Waiting,
        /// The encoder has started and is connecting to the server.
        Starting,
        /// The encoder has run for `liveAfterMs` and is sending.
        Live,
        /// The encoder stopped. It starts again after a pause.
        Retrying,
        /// Asked for, and impossible as set up: `errorString` says why.
        Failed,
    };
    Q_ENUM(State)

    /// How long the encoder runs before the stream counts as live. A server
    /// that refuses the stream ends the encoder well within it.
    static constexpr int liveAfterMs{3000};
    /// The pause before the encoder starts again, doubling up to the last.
    static constexpr int firstRetryMs{2000};
    static constexpr int lastRetryMs{30000};
    /// A camera silent for this long is streamed as a black picture.
    static constexpr int pictureTimeoutMs{2000};
    /// An encoder that falls this far behind the picture is started again.
    static constexpr int stallTimeoutMs{10000};
    /// Microphone sound older than this when its turn comes is dropped.
    static constexpr int maximumAudioLagMs{250};

    /// No default argument. The QML engine builds a default constructible
    /// singleton itself and never calls `create`, so QML would hold a second
    /// instance that C++ cannot see.
    explicit FeedStream(QObject *parent);
    ~FeedStream() override;

    static FeedStream &instance();
    static FeedStream *create(QQmlEngine *engine, QJSEngine *scriptEngine);

    bool available() const;
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    QString address() const { return m_address; }
    void setAddress(const QString &address);
    QString addressProblem() const;
    bool overlay() const { return m_overlay; }
    void setOverlay(bool overlay);
    bool audio() const { return m_audio; }
    void setAudio(bool audio);
    int frameRate() const { return m_frameRate; }
    void setFrameRate(int frameRate);
    int maxSide() const { return m_maxSide; }
    void setMaxSide(int maxSide);
    State state() const { return m_state; }
    QString status() const;
    QString errorString() const { return m_errorString; }
    QString outputResolution() const;

    /// Why the stream cannot start as set up, or an empty string.
    QString startProblem() const;

    /// The state and the settings, one per line, as the `stream` remote
    /// command answers.
    QStringList describe() const;

    /// The ffmpeg to run: the `Stream/encoder` setting when set, otherwise
    /// the one on the PATH. Empty when there is none.
    QString encoderProgram() const;

    /// Whether the stream takes a camera picture now. True at most
    /// `frameRate` times a second, and only while the stream runs, so that a
    /// picture is converted for it only when it is used.
    bool wantsFrame() const;
    /// The newest camera picture, upright and unmirrored, at any size.
    void pushFrame(const QImage &frame);

    /// Whether the stream draws an overlay, and so needs one.
    bool wantsOverlay() const;
    /// Replaces what is drawn over every picture from now on.
    void setOverlayMarks(const StreamOverlay &overlay);

    /// Whether the stream sends sound, and so takes microphone samples.
    bool wantsAudio() const;
    /// Microphone samples at 16 kHz mono, from -1 to 1.
    void pushAudio(const float *samples, qsizetype count);

    /// Stops the encoder and its thread. The application calls it on the
    /// instance as it quits.
    void shutDown();

signals:
    void settingsChanged();
    void stateChanged();

private:
    friend class StreamEncoder;

    /// What the encoder thread and the camera side share.
    struct Shared;

    /// Starts, restarts or stops the encoder to match the settings.
    void apply();
    void stopEncoder();
    void save() const;
    /// A report from the encoder of generation `generation`. Reports from an
    /// encoder configured before the latest `apply` are dropped.
    void report(quint64 generation, State state, const QString &error, const QSize &size, int retryMs);
    void setState(State state, const QString &error, const QSize &size, int retryMs);

    std::unique_ptr<Shared> m_shared;
    QThread m_thread;
    StreamEncoder *m_encoder{nullptr};
    quint64 m_generation{0};

    bool m_enabled{false};
    QString m_address;
    bool m_overlay{false};
    bool m_audio{true};
    int m_frameRate{StreamFormat::defaultFrameRate};
    int m_maxSide{StreamFormat::defaultMaxSide};

    State m_state{State::Off};
    QString m_errorString;
    QSize m_outputSize;
    int m_retryMs{0};
    /// When the last picture was taken, on the shared clock, or -1.
    qint64 m_lastFrameMs{-1};
};

} // namespace Kerfur

#endif // KERFUR_FEEDSTREAM_H
