// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_STREAMFORMAT_H
#define KERFUR_STREAMFORMAT_H

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace Kerfur {

/// What the models saw, drawn over a streamed picture. Every point is
/// normalized to the camera picture as it is streamed: unmirrored, (0, 0) at
/// its top left and (1, 1) at its bottom right.
struct StreamOverlay
{
    struct Box
    {
        QRectF rect;
        QColor colour;
        /// Written above the box. Empty for none.
        QString label;
    };

    struct Line
    {
        QPointF from;
        QPointF to;
        QColor colour;
    };

    QList<Box> boxes;
    QList<Line> lines;

    bool isEmpty() const { return boxes.isEmpty() && lines.isEmpty(); }
};

/// How the camera and the microphone are encoded and sent to a media server.
///
/// The picture goes to the encoder as raw RGBX frames at a constant rate, the
/// sound as 16 kHz mono signed 16 bit samples. The encoder (ffmpeg) turns
/// them into H.264 and AAC and publishes them to the address.
namespace StreamFormat {

inline constexpr int sampleRate{16000};
inline constexpr int bytesPerSample{2};
inline constexpr int bytesPerPixel{4};

inline constexpr int defaultFrameRate{10};
inline constexpr int minimumFrameRate{1};
inline constexpr int maximumFrameRate{30};

/// The longer side of the streamed picture. The camera picture is reduced
/// to it and never enlarged past what the camera delivers.
inline constexpr int defaultMaxSide{1280};
inline constexpr int minimumMaxSide{320};
inline constexpr int maximumMaxSide{1920};

/// The address schemes the encoder may publish to.
QStringList addressSchemes();

/// Why `address` cannot be streamed to, or an empty string when it can: it
/// must be a valid URL with a host and one of `addressSchemes`.
QString addressProblem(const QString &address);

/// `address` without its password, for logs and status lines.
QString displayAddress(const QString &address);

/// The size of the streamed picture for camera frames of `frame`: reduced to
/// fit `maxSide`, never enlarged, both sides even (H.264 in 4:2:0 needs
/// them so). An empty size for an empty frame.
QSize outputSize(const QSize &frame, int maxSide);

/// The bit rate the picture is encoded at, in kbit/s.
int videoKilobits(const QSize &size, int frameRate);

/// The encoder's command line, after the program name: raw video on standard
/// input, raw sound on file descriptor `audioDescriptor` when `audio` is set,
/// published to `address`.
QStringList encoderArguments(const QString &address,
                             const QSize &size,
                             int frameRate,
                             bool audio,
                             int audioDescriptor);

/// How many units at `perSecond` fit in `elapsedNs`: frames or samples due
/// since the stream started.
qint64 unitsDue(qint64 elapsedNs, qint64 perSecond);

/// One streamed frame of `size`, in `QImage::Format_RGBX8888`: `camera` fitted
/// in and centred on black, with `overlay` drawn over it when given. A null
/// `camera` gives a black frame.
QImage composeFrame(const QImage &camera, const QSize &size, const StreamOverlay *overlay);

/// Draws `overlay` over `target`, the part of `image` the camera picture
/// covers.
void paintOverlay(QImage &image, const QRect &target, const StreamOverlay &overlay);

} // namespace StreamFormat

/// Microphone samples waiting for the stream.
///
/// The stream takes samples at its own clock. `take` hands out exactly as
/// many as asked: the oldest waiting first, silence where the microphone has
/// sent too few, and samples that have waited longer than `maximumLag` are
/// dropped, so the sound never drifts behind the picture.
class StreamAudioBuffer
{
public:
    explicit StreamAudioBuffer(qsizetype maximumLagSamples);

    void append(const float *samples, qsizetype count);
    /// `count` samples as little endian signed 16 bit.
    QByteArray take(qsizetype count);
    /// Drops `count` samples, or every waiting one if there are fewer.
    void skip(qsizetype count);
    qsizetype waiting() const { return m_samples.size() - m_read; }
    void clear();

private:
    qsizetype m_maximumLag{0};
    QList<qint16> m_samples;
    qsizetype m_read{0};
};

} // namespace Kerfur

#endif // KERFUR_STREAMFORMAT_H
