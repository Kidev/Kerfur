// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_BLINKER_H
#define KERFUR_BLINKER_H

#include <QList>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>

#include <functional>

namespace Kerfur {

/// One blink and the wait before it, in milliseconds.
///
/// The eyes stay open for `waitMs`, then `phasesMs` alternates closed and open
/// times, starting and ending with a closed one: one entry for a single
/// blink, three for a double one.
struct BlinkPlan
{
    int waitMs{0};
    QList<int> phasesMs;

    bool isDouble() const { return phasesMs.size() > 1; }
};

/// Draws blinks at random. `draw` returns numbers spread evenly over [0, 1).
///
/// The eyes stay open for 4 to 10 seconds and close for 100 to 200 ms. After
/// a wait of 9 seconds or more, half of the blinks are double, with the eyes
/// open for 100 to 200 ms between the two closings.
namespace BlinkSchedule {

inline constexpr int minimumWaitMs{4000};
inline constexpr int maximumWaitMs{10000};
/// The shortest wait that may end in a double blink.
inline constexpr int doubleBlinkFromMs{maximumWaitMs - 1000};
inline constexpr double doubleBlinkChance{0.5};
inline constexpr int shortestClosedMs{100};
inline constexpr int longestClosedMs{200};

/// A whole number of milliseconds from `lowest` to `highest`, both included,
/// for a draw of `unit` in [0, 1).
int spread(double unit, int lowest, int highest);

/// The next blink. Draws the wait, then the closed time, then, after a long
/// enough wait, whether the blink is double, and for a double one the open
/// gap and the second closed time.
BlinkPlan next(const std::function<double()> &draw);

/// A single blink with no wait.
BlinkPlan immediate(const std::function<double()> &draw);

} // namespace BlinkSchedule

/// Closes the eyes now and then, as `BlinkSchedule` draws it.
///
/// `closed` is true while the eyes are shut in a blink. The face shows its
/// closed eyes for as long as it is, and nothing else here touches the face.
class Blinker : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /// Whether blinks are drawn. Stopping opens the eyes at once, and the
    /// first blink after a start follows a full wait.
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    /// Whether the eyes are shut in a blink.
    Q_PROPERTY(bool closed READ closed NOTIFY closedChanged)

public:
    explicit Blinker(QObject *parent = nullptr);

    bool running() const { return m_running; }
    void setRunning(bool running);
    bool closed() const { return m_closed; }

    /// The source of the numbers blinks are drawn from, spread evenly over
    /// [0, 1). `QRandomGenerator::global()` until set.
    void setDraw(std::function<double()> draw);

    /// Blinks once, now, and counts the wait for the next blink from the end
    /// of this one. Does nothing while stopped.
    Q_INVOKABLE void blink();

signals:
    void runningChanged();
    void closedChanged();

private:
    /// Waits for `plan`, eyes open.
    void wait(const BlinkPlan &plan);
    /// The current wait or phase is over.
    void step();
    void setClosed(bool closed);

    std::function<double()> m_draw;
    /// The phases of the blink still to come, the first starting at the
    /// next step.
    QList<int> m_phases;
    QTimer m_timer;
    bool m_running{false};
    bool m_closed{false};
};

} // namespace Kerfur

#endif // KERFUR_BLINKER_H
