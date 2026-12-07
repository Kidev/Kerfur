// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "pupilreach.h"

#include <QHash>

#include <algorithm>
#include <cmath>

namespace Kerfur {

namespace {

// Steps per pixel when walking from the centre towards a direction: fine
// enough to visit every pixel a line crosses.
constexpr int walkSteps{16};

QPoint rounded(const QPointF &point)
{
    return QPoint{static_cast<int>(std::lround(point.x())), static_cast<int>(std::lround(point.y()))};
}

bool sortedByRow(const QPoint &a, const QPoint &b)
{
    return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
}

} // namespace

QBitArray litPixels(const QList<QPointF> &corners, const QSize &size, int supersample, int litSamples)
{
    const int width{size.width()};
    const int height{size.height()};
    QBitArray lit{static_cast<qsizetype>(std::max(0, width * height))};
    if (width <= 0 || height <= 0 || supersample <= 0) {
        return lit;
    }
    const int samplesWide{width * supersample};
    const int samplesHigh{height * supersample};
    // A sample inside two triangles counts once.
    QBitArray covered{static_cast<qsizetype>(samplesWide) * samplesHigh};
    for (qsizetype t{0}; t + 2 < corners.size(); t += 3) {
        const QPointF a{corners.at(t) * supersample};
        const QPointF b{corners.at(t + 1) * supersample};
        const QPointF c{corners.at(t + 2) * supersample};
        const int left{std::max(0, static_cast<int>(std::floor(std::min({a.x(), b.x(), c.x()}))))};
        const int right{std::min(samplesWide - 1, static_cast<int>(std::ceil(std::max({a.x(), b.x(), c.x()}))))};
        const int top{std::max(0, static_cast<int>(std::floor(std::min({a.y(), b.y(), c.y()}))))};
        const int bottom{std::min(samplesHigh - 1, static_cast<int>(std::ceil(std::max({a.y(), b.y(), c.y()}))))};
        const auto side = [](const QPointF &from, const QPointF &to, double x, double y) {
            return (to.x() - from.x()) * (y - from.y()) - (to.y() - from.y()) * (x - from.x());
        };
        for (int sy{top}; sy <= bottom; ++sy) {
            const double y{sy + 0.5};
            for (int sx{left}; sx <= right; ++sx) {
                const double x{sx + 0.5};
                const double ab{side(a, b, x, y)};
                const double bc{side(b, c, x, y)};
                const double ca{side(c, a, x, y)};
                // Either winding: the rig keeps no consistent one.
                if ((ab >= 0.0 && bc >= 0.0 && ca >= 0.0) || (ab <= 0.0 && bc <= 0.0 && ca <= 0.0)) {
                    covered.setBit(static_cast<qsizetype>(sy) * samplesWide + sx);
                }
            }
        }
    }
    for (int py{0}; py < height; ++py) {
        for (int px{0}; px < width; ++px) {
            int inside{0};
            for (int j{0}; j < supersample; ++j) {
                const qsizetype row{static_cast<qsizetype>(py * supersample + j) * samplesWide};
                for (int i{0}; i < supersample; ++i) {
                    if (covered.testBit(row + px * supersample + i)) {
                        ++inside;
                    }
                }
            }
            if (inside >= litSamples) {
                lit.setBit(static_cast<qsizetype>(py) * width + px);
            }
        }
    }
    return lit;
}

QList<QPoint> enclosedRegion(const QBitArray &lit, const QSize &size, const QPoint &seed)
{
    const int width{size.width()};
    const int height{size.height()};
    const auto inside = [width, height](const QPoint &p) {
        return p.x() >= 0 && p.y() >= 0 && p.x() < width && p.y() < height;
    };
    const auto index = [width](const QPoint &p) { return static_cast<qsizetype>(p.y()) * width + p.x(); };
    if (lit.size() != static_cast<qsizetype>(width) * height || !inside(seed) || lit.testBit(index(seed))) {
        return {};
    }
    QBitArray seen{lit.size()};
    QList<QPoint> region{seed};
    seen.setBit(index(seed));
    for (qsizetype next{0}; next < region.size(); ++next) {
        const QPoint p{region.at(next)};
        if (p.x() == 0 || p.y() == 0 || p.x() == width - 1 || p.y() == height - 1) {
            return {};
        }
        for (const QPoint &step : {QPoint{1, 0}, QPoint{-1, 0}, QPoint{0, 1}, QPoint{0, -1}}) {
            const QPoint n{p + step};
            if (!lit.testBit(index(n)) && !seen.testBit(index(n))) {
                seen.setBit(index(n));
                region.append(n);
            }
        }
    }
    std::sort(region.begin(), region.end(), sortedByRow);
    return region;
}

PupilReach::PupilReach()
    : m_reachable{1, true}
{
}

PupilReach PupilReach::measure(const FaceRig &rig, const FacePose &slot, const QVariantMap &inputs, int bone,
                               int limit)
{
    PupilReach reach;
    if (bone < 0 || bone >= rig.boneCount() || limit <= 0) {
        return reach;
    }
    const QSize size{rig.pictureSize()};
    const FacePose rest{rig.evaluate(slot, inputs, {})};
    const QPoint seed{rounded(rig.picturePoint(rig.componentTransforms(rest).at(bone).translation))};
    const QList<QPoint> hole{enclosedRegion(litPixels(rig.draw(rest), size), size, seed)};
    if (hole.isEmpty()) {
        return reach;
    }

    const auto keepsHole = [&](const QPoint &offset) {
        const QHash<int, QVector3D> moved{{bone, rig.pictureOffset(QPointF{offset})}};
        const QList<QPoint> region{
            enclosedRegion(litPixels(rig.draw(rig.evaluate(slot, inputs, moved)), size), size, seed + offset)};
        if (region.size() != hole.size()) {
            return false;
        }
        for (qsizetype i{0}; i < hole.size(); ++i) {
            if (region.at(i) != hole.at(i) + offset) {
                return false;
            }
        }
        return true;
    };

    // The centre is the rest pose, whose hole is the one compared with.
    return flooded(limit, keepsHole);
}

PupilReach PupilReach::intersected(const PupilReach &other) const
{
    return flooded(std::min(m_limit, other.m_limit),
                   [this, &other](const QPoint &offset) { return reaches(offset) && other.reaches(offset); });
}

PupilReach PupilReach::flooded(int limit, const std::function<bool(const QPoint &)> &allowed)
{
    PupilReach reach;
    reach.m_limit = std::max(0, limit);
    const qsizetype side{2 * reach.m_limit + 1};
    reach.m_reachable = QBitArray{side * side};
    QBitArray tried{side * side};
    QList<QPoint> queue{QPoint{0, 0}};
    tried.setBit(reach.indexOf(QPoint{0, 0}));
    for (qsizetype next{0}; next < queue.size(); ++next) {
        const QPoint offset{queue.at(next)};
        if (!offset.isNull() && !allowed(offset)) {
            continue;
        }
        reach.m_reachable.setBit(reach.indexOf(offset));
        for (const QPoint &step : {QPoint{1, 0}, QPoint{-1, 0}, QPoint{0, 1}, QPoint{0, -1}}) {
            const QPoint n{offset + step};
            const int index{reach.indexOf(n)};
            if (index >= 0 && !tried.testBit(index)) {
                tried.setBit(index);
                queue.append(n);
            }
        }
    }
    return reach;
}

int PupilReach::indexOf(const QPoint &offset) const
{
    if (std::abs(offset.x()) > m_limit || std::abs(offset.y()) > m_limit) {
        return -1;
    }
    return (offset.y() + m_limit) * (2 * m_limit + 1) + offset.x() + m_limit;
}

bool PupilReach::reaches(const QPoint &offset) const
{
    const int index{indexOf(offset)};
    return index >= 0 && m_reachable.testBit(index);
}

QPoint PupilReach::toward(const QPointF &direction, qreal fraction) const
{
    const double length{std::hypot(direction.x(), direction.y())};
    if (!(length > 0.0) || !(fraction > 0.0)) {
        return QPoint{};
    }
    const QPointF unit{direction / length};
    // The last step whose pixel, and every pixel before it, is within reach.
    int farthest{0};
    for (int step{1}; step <= (m_limit + 1) * walkSteps; ++step) {
        if (!reaches(rounded(unit * (static_cast<double>(step) / walkSteps)))) {
            break;
        }
        farthest = step;
    }
    const int wanted{static_cast<int>(std::floor(std::min(1.0, static_cast<double>(fraction)) * farthest))};
    return rounded(unit * (static_cast<double>(wanted) / walkSteps));
}

PupilHold::PupilHold(double margin)
    : m_margin{std::max(0.0, margin)}
{
}

PupilHold::Offsets PupilHold::place(const QPointF &leftAim, const QPointF &rightAim, const Offsets &wanted)
{
    const auto movedFrom{[this](const QPointF &aim, const QPointF &anchor) {
        return std::hypot(aim.x() - anchor.x(), aim.y() - anchor.y()) > m_margin;
    }};
    const bool kept{m_placed && !movedFrom(leftAim, m_leftAnchor) && !movedFrom(rightAim, m_rightAnchor) &&
                    (leftAim != rightAim || m_offsets.left == m_offsets.right)};
    if (kept || (m_placed && wanted == m_offsets)) {
        return m_offsets;
    }
    m_placed = true;
    m_leftAnchor = leftAim;
    m_rightAnchor = rightAim;
    m_offsets = wanted;
    return m_offsets;
}

void PupilHold::reset()
{
    m_placed = false;
}

} // namespace Kerfur
