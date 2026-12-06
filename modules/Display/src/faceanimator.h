// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_FACEANIMATOR_H
#define KERFUR_FACEANIMATOR_H

#include "facerig.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace Kerfur {

/// Plays a rig's animations over time, as the engine's montage slot does.
///
/// One animation loops underneath (`base`). `play` starts another on top of
/// it: it blends in over the rig's montage blend-in time, plays at its own
/// timing and blends out over the blend-out time, the blend out ending with
/// the animation. A new one blends the others out as it blends in. While the
/// animations on top weigh 1 or more together, the base is hidden.
///
/// Blends go through `FaceRig::layered`, so a layer of the face is never
/// half way between shown and hidden, and no frame leaves a shape empty.
///
/// Time only moves through `advance`, so the same calls give the same poses.
class FaceAnimator
{
public:
    explicit FaceAnimator(const FaceRig *rig = nullptr);

    void setRig(const FaceRig *rig);

    /// The animation that loops underneath, or none. Its time carries on
    /// from where it was.
    QString base() const { return m_base; }
    void setBase(const QString &name);

    /// Starts `name` on top. A looping one plays until `stop`. Returns false,
    /// changing nothing, for an animation the rig lacks.
    bool play(const QString &name, bool loop);
    /// Blends `name` out from where it is, wherever it was in its timing. One
    /// still blending in finishes blending in first, so however soon it is
    /// stopped, its full pose is shown.
    void stop(const QString &name);

    void advance(double seconds);

    /// The newest animation on top that is not blending out, or an empty
    /// string. One stopped while blending in counts until it starts blending
    /// out.
    QString playing() const;
    /// The animations on top that ended, oldest first, since the previous
    /// call.
    QStringList takeFinished();

    /// The pose of the slot: the base, and on top of it every animation that
    /// is playing, by weight.
    FacePose pose() const;

    /// Seconds until `pose` can next change: 0 while it is changing, infinity
    /// when nothing will change it again without a call.
    double untilChange() const;

private:
    struct Montage
    {
        QString name;
        const FaceClip *clip{nullptr};
        double time{0.0};
        double weight{0.0};
        bool loop{false};
        /// Weight lost per second once blending out; 0 while it is not.
        double fall{0.0};
        /// Stopped while blending in: it blends out once at full weight.
        bool stopWhenIn{false};
    };

    const FaceRig *m_rig{nullptr};
    QString m_base;
    double m_baseTime{0.0};
    QList<Montage> m_montages;
    QStringList m_finished;

    double blendInRate() const;
    void blendOut(Montage &montage, double seconds) const;
};

} // namespace Kerfur

#endif // KERFUR_FACEANIMATOR_H
