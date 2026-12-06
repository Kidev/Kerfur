// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_VOICEPLAYER_H
#define KERFUR_VOICEPLAYER_H

#include <QObject>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <memory>

namespace Kerfur {

/// Plays one recording at a time: an enrolled voice, for the People section
/// to let a person hear what was taught, or a meow.
///
/// The desktop build plays through Qt Multimedia. The web build hands the
/// file's bytes to a browser `Audio` element instead: Qt's own wasm player
/// routes a local file through a Web Audio context created on the spot, which
/// the browser may leave suspended, and the recording then plays in silence.
/// The page has one such element, so a player that starts a recording there
/// stops the one another player had started.
class VoicePlayer : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /// The recording being played, or an empty URL.
    Q_PROPERTY(QUrl playing READ playing NOTIFY playingChanged)
    /// Why the last recording could not be played, cleared by the next one
    /// that plays.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    /// How long the recording being played lasts, in milliseconds: 0 while
    /// nothing plays and until the recording's length is known.
    Q_PROPERTY(int duration READ duration NOTIFY durationChanged)
    /// Whether a recording starts over each time it ends, until `stop` or
    /// the next `play`. Read when a recording starts.
    Q_PROPERTY(bool loops READ loops WRITE setLoops NOTIFY loopsChanged)

public:
    explicit VoicePlayer(QObject *parent = nullptr);
    ~VoicePlayer() override;

    QUrl playing() const { return m_playing; }
    QString problem() const { return m_problem; }
    int duration() const { return m_duration; }
    bool loops() const { return m_loops; }
    void setLoops(bool loops);

    /// Plays `recording` from its start, stopping whatever was playing. An
    /// empty URL only stops.
    Q_INVOKABLE void play(const QUrl &recording);
    /// `play`, except that it stops instead when `recording` is the one
    /// already playing.
    Q_INVOKABLE void toggle(const QUrl &recording);
    Q_INVOKABLE void stop();

signals:
    void playingChanged();
    void problemChanged();
    void durationChanged();
    void loopsChanged();

private slots:
    /// The recording started under `token` reached its end, or failed.
    void applyPlaybackEnded(int token, bool failed);
    /// The length of the recording started under `token` is known.
    void applyDuration(int token, int milliseconds);

private:
    struct Backend;

    void setPlaying(const QUrl &recording);
    void setProblem(const QString &problem);
    void setDuration(int milliseconds);

    std::unique_ptr<Backend> m_backend;
    QUrl m_playing;
    QString m_problem;
    int m_duration{0};
    bool m_loops{false};
    /// Counts the recordings started, so an end reported for an earlier one
    /// cannot stop a later one.
    int m_token{0};
};

} // namespace Kerfur

#endif // KERFUR_VOICEPLAYER_H
