// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "streamformat.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>
#include <QtEndian>

#include <algorithm>
#include <cmath>

namespace Kerfur {

namespace StreamFormat {

namespace {

constexpr qint64 nanosecondsPerSecond{1'000'000'000};

/// The muxer for each scheme: RTSP for a server such as go2rtc or
/// MediaMTX, FLV over RTMP, MPEG-TS over SRT.
QStringList muxerFor(const QString &scheme)
{
    if (scheme == QLatin1StringView{"rtsp"} || scheme == QLatin1StringView{"rtsps"}) {
        return {QStringLiteral("-f"),
                QStringLiteral("rtsp"),
                QStringLiteral("-rtsp_transport"),
                QStringLiteral("tcp")};
    }
    if (scheme == QLatin1StringView{"rtmp"} || scheme == QLatin1StringView{"rtmps"}) {
        return {QStringLiteral("-f"), QStringLiteral("flv")};
    }
    return {QStringLiteral("-f"), QStringLiteral("mpegts")};
}

int evenAtLeastTwo(int value)
{
    return std::max(2, value - value % 2);
}

} // namespace

QStringList addressSchemes()
{
    return {QStringLiteral("rtsp"),
            QStringLiteral("rtsps"),
            QStringLiteral("rtmp"),
            QStringLiteral("rtmps"),
            QStringLiteral("srt")};
}

QString addressProblem(const QString &address)
{
    const QString trimmed{address.trimmed()};
    if (trimmed.isEmpty()) {
        return QStringLiteral("no address to stream to");
    }
    if (trimmed != address || address.contains(QLatin1Char(' '))) {
        return QStringLiteral("the address holds spaces");
    }
    const QUrl url{address, QUrl::StrictMode};
    if (!url.isValid()) {
        return QStringLiteral("the address is not a valid URL");
    }
    if (!addressSchemes().contains(url.scheme().toLower())) {
        return QStringLiteral("the address must start with %1")
            .arg(addressSchemes().join(QStringLiteral("://, ")) + QStringLiteral("://"));
    }
    if (url.host().isEmpty()) {
        return QStringLiteral("the address names no host");
    }
    return {};
}

QString displayAddress(const QString &address)
{
    const QUrl url{address};
    if (!url.isValid()) {
        return QStringLiteral("(invalid address)");
    }
    return url.toDisplayString(QUrl::RemovePassword);
}

QSize outputSize(const QSize &frame, int maxSide)
{
    if (frame.isEmpty()) {
        return {};
    }
    const int side{std::clamp(maxSide, minimumMaxSide, maximumMaxSide)};
    QSize size{frame};
    if (std::max(size.width(), size.height()) > side) {
        size.scale(side, side, Qt::KeepAspectRatio);
    }
    return QSize{evenAtLeastTwo(size.width()), evenAtLeastTwo(size.height())};
}

int videoKilobits(const QSize &size, int frameRate)
{
    // A tenth of a bit per pixel per frame: clean for a mostly still room at
    // the presets x264 is run with.
    const double bits{0.1 * size.width() * size.height() * std::max(1, frameRate)};
    return std::clamp(static_cast<int>(std::lround(bits / 1000.0)), 300, 8000);
}

QStringList encoderArguments(const QString &address,
                             const QSize &size,
                             int frameRate,
                             bool audio,
                             int audioDescriptor)
{
    const int rate{std::clamp(frameRate, minimumFrameRate, maximumFrameRate)};
    const QString keyInterval{QString::number(2 * rate)};
    const int kilobits{videoKilobits(size, rate)};

    QStringList arguments{
        QStringLiteral("-hide_banner"),
        QStringLiteral("-loglevel"),
        QStringLiteral("error"),
        QStringLiteral("-nostats"),
        QStringLiteral("-f"),
        QStringLiteral("rawvideo"),
        QStringLiteral("-pix_fmt"),
        QStringLiteral("rgb0"),
        QStringLiteral("-video_size"),
        QStringLiteral("%1x%2").arg(size.width()).arg(size.height()),
        QStringLiteral("-framerate"),
        QString::number(rate),
        QStringLiteral("-i"),
        QStringLiteral("pipe:0"),
    };
    if (audio) {
        arguments << QStringLiteral("-f") << QStringLiteral("s16le") << QStringLiteral("-ar")
                  << QString::number(sampleRate) << QStringLiteral("-ac") << QStringLiteral("1")
                  << QStringLiteral("-i") << QStringLiteral("pipe:%1").arg(audioDescriptor);
    }
    arguments << QStringLiteral("-map") << QStringLiteral("0:v:0");
    if (audio) {
        arguments << QStringLiteral("-map") << QStringLiteral("1:a:0");
    }
    arguments << QStringLiteral("-c:v") << QStringLiteral("libx264") << QStringLiteral("-preset")
              << QStringLiteral("ultrafast") << QStringLiteral("-tune")
              << QStringLiteral("zerolatency") << QStringLiteral("-pix_fmt")
              << QStringLiteral("yuv420p") << QStringLiteral("-g") << keyInterval
              << QStringLiteral("-keyint_min") << keyInterval << QStringLiteral("-sc_threshold")
              << QStringLiteral("0") << QStringLiteral("-b:v") << QStringLiteral("%1k").arg(kilobits)
              << QStringLiteral("-maxrate") << QStringLiteral("%1k").arg(kilobits)
              << QStringLiteral("-bufsize") << QStringLiteral("%1k").arg(2 * kilobits);
    if (audio) {
        arguments << QStringLiteral("-c:a") << QStringLiteral("aac") << QStringLiteral("-b:a")
                  << QStringLiteral("48k");
    }
    arguments << muxerFor(QUrl{address}.scheme().toLower()) << address;
    return arguments;
}

qint64 unitsDue(qint64 elapsedNs, qint64 perSecond)
{
    if (elapsedNs <= 0 || perSecond <= 0) {
        return 0;
    }
    // Whole seconds and the rest apart, so that a day of stream does not
    // overflow the product.
    const qint64 seconds{elapsedNs / nanosecondsPerSecond};
    const qint64 rest{elapsedNs % nanosecondsPerSecond};
    return seconds * perSecond + rest * perSecond / nanosecondsPerSecond;
}

QImage composeFrame(const QImage &camera, const QSize &size, const StreamOverlay *overlay)
{
    if (size.isEmpty()) {
        return {};
    }
    if (camera.isNull()) {
        QImage black{size, QImage::Format_RGBX8888};
        black.fill(Qt::black);
        return black;
    }

    const QSize fitted{camera.size().scaled(size, Qt::KeepAspectRatio)};
    const QRect target{QPoint{(size.width() - fitted.width()) / 2,
                              (size.height() - fitted.height()) / 2},
                       fitted};
    QImage frame;
    if (fitted == size) {
        frame = (camera.size() == size ? camera
                                       : camera.scaled(size,
                                                       Qt::IgnoreAspectRatio,
                                                       Qt::SmoothTransformation))
                    .convertToFormat(QImage::Format_RGBX8888);
    } else {
        frame = QImage{size, QImage::Format_RGBX8888};
        frame.fill(Qt::black);
        QPainter painter{&frame};
        painter.drawImage(target,
                          camera.scaled(fitted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    }
    if (overlay != nullptr && !overlay->isEmpty()) {
        paintOverlay(frame, target, *overlay);
    }
    return frame;
}

void paintOverlay(QImage &image, const QRect &target, const StreamOverlay &overlay)
{
    if (image.isNull() || target.isEmpty()) {
        return;
    }
    const auto place{[&target](const QPointF &point) {
        return QPointF{target.x() + point.x() * target.width(),
                       target.y() + point.y() * target.height()};
    }};
    // Sized from the picture, so a box reads the same at 640 as at 1920.
    const qreal stroke{std::max(2.0, target.height() / 360.0)};

    QPainter painter{&image};
    painter.setRenderHint(QPainter::Antialiasing);

    for (const StreamOverlay::Line &line : overlay.lines) {
        painter.setPen(QPen{line.colour, stroke, Qt::SolidLine, Qt::RoundCap});
        painter.drawLine(place(line.from), place(line.to));
    }

    QFont font{painter.font()};
    font.setPixelSize(std::max(12, target.height() / 36));
    font.setBold(true);
    painter.setFont(font);
    const QFontMetricsF metrics{font};
    for (const StreamOverlay::Box &box : overlay.boxes) {
        const QRectF rect{place(box.rect.topLeft()), place(box.rect.bottomRight())};
        painter.setPen(QPen{box.colour, stroke});
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(rect);
        if (box.label.isEmpty()) {
            continue;
        }
        // Above the box, or inside its top when the box touches the top.
        const QSizeF textSize{metrics.horizontalAdvance(box.label) + 2 * stroke,
                              metrics.height()};
        QPointF corner{rect.left(), rect.top() - textSize.height()};
        if (corner.y() < target.top()) {
            corner.setY(rect.top());
        }
        const QRectF label{corner, textSize};
        painter.fillRect(label, QColor{0, 0, 0, 200});
        painter.setPen(box.colour);
        painter.drawText(label, Qt::AlignCenter, box.label);
    }
}

} // namespace StreamFormat

StreamAudioBuffer::StreamAudioBuffer(qsizetype maximumLagSamples)
    : m_maximumLag{std::max<qsizetype>(0, maximumLagSamples)}
{
}

void StreamAudioBuffer::append(const float *samples, qsizetype count)
{
    if (samples == nullptr || count <= 0) {
        return;
    }
    // Compacted before growing past what one take could ever need.
    if (m_read > 0 && m_read >= m_samples.size() / 2) {
        m_samples.remove(0, m_read);
        m_read = 0;
    }
    m_samples.reserve(m_samples.size() + count);
    for (qsizetype index{0}; index < count; ++index) {
        const float clamped{std::clamp(samples[index], -1.0F, 1.0F)};
        m_samples.append(static_cast<qint16>(std::lround(clamped * 32767.0F)));
    }
    // Bounded whether or not anything takes: one second past the lag allowed
    // is more than any take between two ticks of the stream asks for.
    const qsizetype ceiling{m_maximumLag + StreamFormat::sampleRate};
    if (waiting() > ceiling) {
        m_read += waiting() - ceiling;
    }
}

QByteArray StreamAudioBuffer::take(qsizetype count)
{
    if (count <= 0) {
        return {};
    }
    // Whatever would still wait past the lag allowed once `count` are taken
    // is too old to play with the picture.
    const qsizetype excess{waiting() - count - m_maximumLag};
    if (excess > 0) {
        m_read += excess;
    }

    QByteArray bytes{count * StreamFormat::bytesPerSample, Qt::Initialization::Uninitialized};
    auto *out{reinterpret_cast<uchar *>(bytes.data())};
    const qsizetype available{std::min(count, waiting())};
    for (qsizetype index{0}; index < available; ++index) {
        qToLittleEndian<qint16>(m_samples.at(m_read + index), out + index * StreamFormat::bytesPerSample);
    }
    std::fill(out + available * StreamFormat::bytesPerSample,
              out + count * StreamFormat::bytesPerSample,
              uchar{0});
    m_read += available;
    if (m_read == m_samples.size()) {
        m_samples.clear();
        m_read = 0;
    }
    return bytes;
}

void StreamAudioBuffer::skip(qsizetype count)
{
    m_read += std::clamp<qsizetype>(count, 0, waiting());
    if (m_read == m_samples.size()) {
        m_samples.clear();
        m_read = 0;
    }
}

void StreamAudioBuffer::clear()
{
    m_samples.clear();
    m_read = 0;
}

} // namespace Kerfur
