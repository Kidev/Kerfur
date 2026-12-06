// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_PUPILREACH_H
#define KERFUR_PUPILREACH_H

#include "facerig.h"

#include <QBitArray>
#include <QList>
#include <QPoint>
#include <QPointF>
#include <QSize>
#include <QVariantMap>

#include <functional>

namespace Kerfur {

/// Sample points across and down each pixel of the picture, and how many of
/// them a shape has to cover for the LED panel to light the pixel. Keep both
/// equal to the constants of shaders/ledfade.frag.
inline constexpr int ledSupersample{4};
inline constexpr int ledLitSamples{3};

/// The pixels of a picture `size` pixels large that the triangles `corners`
/// (three corners each, in pixels) light, row after row. A pixel is lit when
/// `litSamples` of its `supersample` by `supersample` sample points, at the
/// centres of an even grid across it, fall inside a triangle.
QBitArray litPixels(const QList<QPointF> &corners, const QSize &size, int supersample = ledSupersample,
                    int litSamples = ledLitSamples);

/// The unlit pixels that `seed` reaches through the sides of unlit pixels,
/// sorted by row and then column. Empty when `seed` is lit or outside the
/// picture, or when the region reaches the edge of the picture.
QList<QPoint> enclosedRegion(const QBitArray &lit, const QSize &size, const QPoint &seed);

/// The whole-pixel offsets one pupil of the face can be moved by.
///
/// A pupil is a hole in the rim of an open eye, and the hole moves with its
/// bone. An offset is within reach when the hole, as the LED panel lights the
/// picture, keeps its shape and stays closed: at least one lit pixel of the
/// rim stays between it and the rest of the picture. The reach holds the
/// offsets connected to the centre through other offsets within reach.
///
/// A reach that was never measured holds the centre alone.
class PupilReach
{
public:
    PupilReach();

    /// The reach of the hole that `bone` moves, in the pose `slot` gives
    /// through the rig's graph with `inputs`, looked for up to `limit` pixels
    /// away on each axis. Holds the centre alone when the bone's origin is not
    /// inside a closed hole in that pose.
    static PupilReach measure(const FaceRig &rig, const FacePose &slot, const QVariantMap &inputs, int bone,
                              int limit = 16);

    bool reaches(const QPoint &offset) const;
    /// The offsets within this reach and `other` both, connected to the
    /// centre through such offsets.
    PupilReach intersected(const PupilReach &other) const;
    /// How many offsets are within reach, the centre included.
    int count() const { return static_cast<int>(m_reachable.count(true)); }

    /// The offset `fraction` of the way from the centre towards the farthest
    /// offset within reach in the direction of `direction`, each offset on
    /// the way within reach too. A `fraction` above 1 counts as 1.
    QPoint toward(const QPointF &direction, qreal fraction) const;

private:
    int indexOf(const QPoint &offset) const;
    /// The offsets up to `limit` pixels away on each axis that `allowed`
    /// accepts and that connect to the centre through such offsets. The
    /// centre is always among them.
    static PupilReach flooded(int limit, const std::function<bool(const QPoint &)> &allowed);

    int m_limit{0};
    QBitArray m_reachable;
};

} // namespace Kerfur

#endif // KERFUR_PUPILREACH_H
