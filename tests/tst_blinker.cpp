// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "blinker.h"

#include <QElapsedTimer>
#include <QList>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <functional>

using namespace Kerfur;

namespace {

/// Hands out `values` in order, then the last one forever.
std::function<double()> drawing(QList<double> values)
{
    return [values, index = qsizetype{0}]() mutable {
        const double value{values.at(std::min(index, values.size() - 1))};
        ++index;
        return value;
    };
}

} // namespace

/// When the eyes blink and for how long: a random wait of 4 to 10 seconds, a
/// closing of 100 to 200 ms, and a double blink for half of the longest waits.
class TestBlinker : public QObject
{
    Q_OBJECT

private slots:
    void spreadCoversBothEnds();
    void waitAndClosingStayInTheirRanges();
    void shortWaitIsASingleBlink();
    void longWaitIsDoubleHalfOfTheTime();
    void doubleBlinkAlternatesClosedOpenClosed();
    void immediateBlinkHasNoWait();

    void blinksAfterTheWaitForTheDrawnTime();
    void doubleBlinkClosesTwice();
    void blinkNowRestartsTheWait();
    void blinkNowDoesNothingWhileStopped();
    void stoppingOpensTheEyes();
};

void TestBlinker::spreadCoversBothEnds()
{
    QCOMPARE(BlinkSchedule::spread(0.0, 100, 200), 100);
    QCOMPARE(BlinkSchedule::spread(0.5, 100, 200), 150);
    QCOMPARE(BlinkSchedule::spread(0.999999, 100, 200), 200);
    QCOMPARE(BlinkSchedule::spread(1.0, 100, 200), 200);
    QCOMPARE(BlinkSchedule::spread(-1.0, 100, 200), 100);
}

void TestBlinker::waitAndClosingStayInTheirRanges()
{
    for (const double unit : {0.0, 0.25, 0.5, 0.75, 0.999999}) {
        const BlinkPlan plan{BlinkSchedule::next(drawing({unit}))};
        QVERIFY(plan.waitMs >= BlinkSchedule::minimumWaitMs);
        QVERIFY(plan.waitMs <= BlinkSchedule::maximumWaitMs);
        QVERIFY(!plan.phasesMs.isEmpty());
        for (const int phase : plan.phasesMs) {
            QVERIFY(phase >= BlinkSchedule::shortestClosedMs);
            QVERIFY(phase <= BlinkSchedule::longestClosedMs);
        }
    }
    QCOMPARE(BlinkSchedule::next(drawing({0.0})).waitMs, 4000);
    QCOMPARE(BlinkSchedule::next(drawing({0.999999})).waitMs, 10000);
}

/// A wait under 9 seconds never asks for the double blink draw.
void TestBlinker::shortWaitIsASingleBlink()
{
    // 4000 + 0.83 * 6001 = 8980 ms, then a closing, then a draw that would
    // pick a double blink if it were taken.
    const BlinkPlan plan{BlinkSchedule::next(drawing({0.83, 0.5, 0.0}))};
    QVERIFY(plan.waitMs < BlinkSchedule::doubleBlinkFromMs);
    QCOMPARE(plan.phasesMs.size(), 1);
    QVERIFY(!plan.isDouble());
}

void TestBlinker::longWaitIsDoubleHalfOfTheTime()
{
    // 4000 + 0.84 * 6001 = 9040 ms.
    const BlinkPlan doubled{BlinkSchedule::next(drawing({0.84, 0.5, 0.49, 0.5, 0.5}))};
    QVERIFY(doubled.waitMs >= BlinkSchedule::doubleBlinkFromMs);
    QVERIFY(doubled.isDouble());

    const BlinkPlan single{BlinkSchedule::next(drawing({0.84, 0.5, 0.5}))};
    QVERIFY(single.waitMs >= BlinkSchedule::doubleBlinkFromMs);
    QVERIFY(!single.isDouble());

    // Over evenly spread draws, half of the long waits end in a double blink.
    int longWaits{0};
    int doubles{0};
    for (int wait{0}; wait < 100; ++wait) {
        for (int choice{0}; choice < 100; ++choice) {
            const BlinkPlan plan{BlinkSchedule::next(
                drawing({(wait + 0.5) / 100.0, 0.5, (choice + 0.5) / 100.0, 0.5, 0.5}))};
            if (plan.waitMs >= BlinkSchedule::doubleBlinkFromMs) {
                ++longWaits;
                doubles += plan.isDouble() ? 1 : 0;
            } else {
                QVERIFY(!plan.isDouble());
            }
        }
    }
    QVERIFY(longWaits > 0);
    QCOMPARE(doubles * 2, longWaits);
}

void TestBlinker::doubleBlinkAlternatesClosedOpenClosed()
{
    const BlinkPlan plan{BlinkSchedule::next(drawing({0.9, 0.0, 0.0, 0.5, 0.999999}))};
    QCOMPARE(plan.phasesMs, (QList<int>{100, 150, 200}));
}

void TestBlinker::immediateBlinkHasNoWait()
{
    const BlinkPlan plan{BlinkSchedule::immediate(drawing({0.5}))};
    QCOMPARE(plan.waitMs, 0);
    QCOMPARE(plan.phasesMs, (QList<int>{150}));
}

void TestBlinker::blinksAfterTheWaitForTheDrawnTime()
{
    Blinker blinker;
    // 4000 ms open, 200 ms closed, and the same again after.
    blinker.setDraw(drawing({0.0, 0.999999}));
    QSignalSpy closed{&blinker, &Blinker::closedChanged};
    QElapsedTimer clock;
    clock.start();
    blinker.setRunning(true);
    QVERIFY(!blinker.closed());

    QTRY_VERIFY_WITH_TIMEOUT(blinker.closed(), 5000);
    const qint64 closedAt{clock.elapsed()};
    QVERIFY2(closedAt >= 3990, qPrintable(QString::number(closedAt)));
    QTRY_VERIFY_WITH_TIMEOUT(!blinker.closed(), 1000);
    const qint64 openedAt{clock.elapsed()};
    QVERIFY2(openedAt - closedAt >= 190, qPrintable(QString::number(openedAt - closedAt)));
    QVERIFY2(openedAt - closedAt < 400, qPrintable(QString::number(openedAt - closedAt)));
    QCOMPARE(closed.count(), 2);
}

void TestBlinker::doubleBlinkClosesTwice()
{
    Blinker blinker;
    // 4000 + 0.84 * 6001 = 9040 ms open, then a double blink: 100 ms closed,
    // 100 ms open, 100 ms closed.
    blinker.setDraw(drawing({0.84, 0.0, 0.0, 0.0, 0.0, 0.999999}));
    QSignalSpy closed{&blinker, &Blinker::closedChanged};
    QElapsedTimer clock;
    clock.start();
    blinker.setRunning(true);

    QTRY_VERIFY_WITH_TIMEOUT(blinker.closed(), 10000);
    QVERIFY2(clock.elapsed() >= 9030, qPrintable(QString::number(clock.elapsed())));
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 4, 1000);
    QVERIFY(!blinker.closed());
    const qint64 doubleMs{clock.elapsed() - 9040};
    QVERIFY2(doubleMs < 600, qPrintable(QString::number(doubleMs)));
    QTest::qWait(300);
    QCOMPARE(closed.count(), 4);
}

void TestBlinker::blinkNowRestartsTheWait()
{
    Blinker blinker;
    blinker.setDraw(drawing({0.0, 0.0}));
    blinker.setRunning(true);
    QTest::qWait(3000);

    // Each change timed as it happens: a QTRY notices it up to a poll late.
    QElapsedTimer clock;
    QList<qint64> changedAt;
    connect(&blinker, &Blinker::closedChanged, &blinker, [&clock, &changedAt]() {
        changedAt.append(clock.elapsed());
    });
    clock.start();
    blinker.blink();
    QVERIFY(blinker.closed());
    QTRY_VERIFY_WITH_TIMEOUT(!blinker.closed(), 1000);

    // The wait drawn at the start would have ended a second after the forced
    // blink. The next blink comes a full wait after the forced one instead.
    QTest::qWait(1500);
    QVERIFY(!blinker.closed());
    QTRY_VERIFY_WITH_TIMEOUT(blinker.closed(), 4000);
    QCOMPARE(changedAt.size(), 3);
    const qint64 waited{changedAt.at(2) - changedAt.at(1)};
    QVERIFY2(waited >= 3990, qPrintable(QString::number(waited)));
}

void TestBlinker::blinkNowDoesNothingWhileStopped()
{
    Blinker blinker;
    QSignalSpy closed{&blinker, &Blinker::closedChanged};
    blinker.blink();
    QVERIFY(!blinker.closed());
    QTest::qWait(300);
    QCOMPARE(closed.count(), 0);
}

void TestBlinker::stoppingOpensTheEyes()
{
    Blinker blinker;
    blinker.setDraw(drawing({0.0, 0.999999}));
    blinker.setRunning(true);
    blinker.blink();
    QVERIFY(blinker.closed());
    blinker.setRunning(false);
    QVERIFY(!blinker.closed());
    QTest::qWait(400);
    QVERIFY(!blinker.closed());
}

QTEST_GUILESS_MAIN(TestBlinker)

#include "tst_blinker.moc"
