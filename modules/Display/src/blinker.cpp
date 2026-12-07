// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "blinker.h"

#include <QRandomGenerator>

#include <algorithm>
#include <cmath>
#include <utility>

namespace Kerfur {

namespace BlinkSchedule {

int spread(double unit, int lowest, int highest)
{
    const double clamped{std::clamp(unit, 0.0, 1.0)};
    const int span{highest - lowest + 1};
    return std::min(highest, lowest + static_cast<int>(std::floor(clamped * span)));
}

BlinkPlan next(const std::function<double()> &draw)
{
    BlinkPlan plan;
    plan.waitMs = spread(draw(), minimumWaitMs, maximumWaitMs);
    plan.phasesMs.append(spread(draw(), shortestClosedMs, longestClosedMs));
    if (plan.waitMs >= doubleBlinkFromMs && draw() < doubleBlinkChance) {
        plan.phasesMs.append(spread(draw(), shortestClosedMs, longestClosedMs));
        plan.phasesMs.append(spread(draw(), shortestClosedMs, longestClosedMs));
    }
    return plan;
}

BlinkPlan immediate(const std::function<double()> &draw)
{
    BlinkPlan plan;
    plan.phasesMs.append(spread(draw(), shortestClosedMs, longestClosedMs));
    return plan;
}

} // namespace BlinkSchedule

Blinker::Blinker(QObject *parent)
    : QObject{parent}
    , m_draw{[]() { return QRandomGenerator::global()->generateDouble(); }}
{
    m_timer.setSingleShot(true);
    // A blink lasts a tenth of a second, and a coarse timer may run 5% late.
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Blinker::step);
}

void Blinker::setRunning(bool running)
{
    if (m_running == running) {
        return;
    }
    m_running = running;
    if (m_running) {
        wait(BlinkSchedule::next(m_draw));
    } else {
        m_timer.stop();
        m_phases.clear();
        setClosed(false);
    }
    emit runningChanged();
}

void Blinker::setDraw(std::function<double()> draw)
{
    m_draw = std::move(draw);
}

void Blinker::blink()
{
    if (!m_running) {
        return;
    }
    m_phases = BlinkSchedule::immediate(m_draw).phasesMs;
    const int closedMs{m_phases.takeFirst()};
    setClosed(true);
    m_timer.start(closedMs);
}

void Blinker::wait(const BlinkPlan &plan)
{
    setClosed(false);
    m_phases = plan.phasesMs;
    m_timer.start(plan.waitMs);
}

void Blinker::step()
{
    if (!m_running) {
        return;
    }
    if (m_phases.isEmpty()) {
        // The last closing is over.
        wait(BlinkSchedule::next(m_draw));
        return;
    }
    // Phases alternate, so each one turns the eyes the other way.
    const int phaseMs{m_phases.takeFirst()};
    setClosed(!m_closed);
    m_timer.start(phaseMs);
}

void Blinker::setClosed(bool closed)
{
    if (m_closed == closed) {
        return;
    }
    m_closed = closed;
    emit closedChanged();
}

} // namespace Kerfur
