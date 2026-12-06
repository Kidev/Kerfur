// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_FACERIG_H
#define KERFUR_FACERIG_H

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMatrix4x4>
#include <QPointF>
#include <QQuaternion>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector3D>

#include <optional>
#include <utility>

namespace Kerfur {

/// A bone's transform: scale, then rotation, then translation, composed the
/// way the game engine the face comes from composes them.
struct BoneTransform
{
    QVector3D translation{};
    QQuaternion rotation{};
    QVector3D scale{1.0F, 1.0F, 1.0F};
};

/// `local`, given relative to `parent`, in the space `parent` is given in.
BoneTransform composed(const BoneTransform &local, const BoneTransform &parent);
/// `transform` relative to `parent`; the inverse of `composed`.
BoneTransform relativeTo(const BoneTransform &transform, const BoneTransform &parent);
/// `from` moved `weight` of the way to `to`: translation and scale linearly,
/// rotation along the shorter arc.
BoneTransform blended(const BoneTransform &from, const BoneTransform &to, float weight);
QMatrix4x4 matrixOf(const BoneTransform &transform);

/// Every bone's transform relative to its parent, and the value of every
/// curve. A curve named like a morph target of the mesh is that target's
/// weight.
struct FacePose
{
    QList<BoneTransform> bones;
    QHash<QString, float> curves;
};

/// `from` moved `weight` of the way to `to`, bones and curves alike. A curve
/// missing from one pose counts as 0 there.
FacePose blended(const FacePose &from, const FacePose &to, float weight);

/// One animation: keys for some bones, evenly spaced over `length` seconds,
/// and curves keyed by time.
class FaceClip
{
public:
    /// Keys of one bone. A channel holds one key, which holds for the whole
    /// clip, or one per frame. An empty channel leaves the bone's reference
    /// value.
    struct Track
    {
        int bone{-1};
        QList<QVector3D> translation;
        QList<QQuaternion> rotation;
        QList<QVector3D> scale;
    };

    double length{0.0};
    int frames{1};
    QList<Track> tracks;
    /// (time, value) pairs in time order, linear in between, held before the
    /// first and after the last.
    QHash<QString, QList<QPointF>> curves;
    /// The spans of time, in order and apart, in which the clip changes the
    /// pose. Between them it holds still.
    QList<std::pair<double, double>> changes;

    /// Writes the clip's value at `time` seconds over `pose`.
    void sampleInto(FacePose &pose, double time) const;
    /// Seconds from `time` until the clip next changes the pose: 0 inside a
    /// change, infinity when nothing changes again. A looping clip wraps.
    double untilChange(double time, bool loop) const;
};

/// A change to one bone made after the animation, in the space each part
/// names. A modifier that ignores a part leaves it alone.
struct BoneModifier
{
    enum class Mode { Ignore, Replace, Additive };
    enum class Space { Component, Parent };

    int bone{-1};
    QVector3D translation{};
    Mode translationMode{Mode::Ignore};
    Space translationSpace{Space::Component};
    /// When set, the input of that name replaces `translation`.
    QString translationInput;
    QQuaternion rotation{};
    Mode rotationMode{Mode::Ignore};
    Space rotationSpace{Space::Component};
    QVector3D scale{1.0F, 1.0F, 1.0F};
    Mode scaleMode{Mode::Ignore};
    Space scaleSpace{Space::Component};
};

/// The face as the game builds it: a skinned mesh of flat shapes in the
/// engine's component space, the animations made for it, and the graph that
/// combines them.
///
/// The graph loops `baseAnimation` under a montage slot, then blends that pose
/// towards a copy of it run through `modifiers`, by the input `blendInput`.
///
/// Each shape of the eyes sits on its own layer of depth, and the animations
/// slide the stack so that one layer sits at depth 0. Only the triangles
/// between `far` and `near` are drawn. The picture is `pictureSize` pixels,
/// spanning `pictureLeft` to `pictureRight` across and `pictureTop` to
/// `pictureBottom` down, in component units.
///
/// A rig only exists once its file has been read whole and found consistent.
class FaceRig
{
public:
    /// The rig `json` describes, or nothing, with the reason in `error`.
    static std::optional<FaceRig> fromJson(const QJsonObject &json, QString *error);

    /// Adds the animations of `json`'s "animations" object, replacing those of
    /// the same name. Nothing is added unless every one of them is consistent.
    bool addAnimations(const QJsonObject &json, QString *error);

    int boneCount() const { return static_cast<int>(m_names.size()); }
    /// The index of the bone called `name`, or -1.
    int boneIndex(const QString &name) const { return m_names.indexOf(name); }
    QString boneName(int index) const { return m_names.value(index); }
    int boneParent(int index) const { return m_parents.value(index, -1); }

    QStringList animationNames() const;
    /// The animation called `name`, or null.
    const FaceClip *clip(const QString &name) const;

    QString baseAnimation() const { return m_baseAnimation; }
    double baseRate() const { return m_baseRate; }
    double montageBlendIn() const { return m_blendIn; }
    double montageBlendOut() const { return m_blendOut; }
    /// The graph's inputs and their values before anything sets them: a
    /// number, or a QVector3D.
    QVariantMap defaultInputs() const { return m_inputs; }
    QString blendInput() const { return m_blendInput; }
    const QList<BoneModifier> &modifiers() const { return m_modifiers; }

    QSize pictureSize() const { return m_pictureSize; }
    /// A move of `pixels` across and down the picture, in component space.
    QVector3D pictureOffset(const QPointF &pixels) const;
    /// Where the component space point `component` falls in the picture, in
    /// pixels.
    QPointF picturePoint(const QVector3D &component) const;

    FacePose referencePose() const;
    /// Every bone's transform in component space.
    QList<BoneTransform> componentTransforms(const FacePose &pose) const;

    /// Applies `modifier` to `pose`, in order: scale, rotation, translation.
    /// The bone's children keep their transforms relative to it.
    void modify(FacePose &pose, const BoneModifier &modifier, const QVector3D &translation) const;
    /// Moves `bone` by `offset` in component space, carrying its children.
    void offset(FacePose &pose, int bone, const QVector3D &offset) const;

    /// `slot`, the pose of the montage slot, through the rest of the graph
    /// with `inputs`, then moved by `offsets` (bone index to a component
    /// space offset).
    FacePose evaluate(const FacePose &slot, const QVariantMap &inputs,
                      const QHash<int, QVector3D> &offsets) const;

    /// `from` moved `weight` of the way to `to`, as `blended` does, except for
    /// depth: as soon as `weight` is above 0, every bone sits at the depth it
    /// has in `to`, and only its place in the picture is blended.
    ///
    /// The layers of the eyes are shown and hidden by depth alone, and an
    /// animation may move two of them in opposite directions, one out of the
    /// drawn band and one into it. Blended linearly, both would stay outside
    /// the band for most of the blend, and the eye would be empty. Moved at
    /// once, one layer replaces the other in a single step. Depth is measured
    /// along the component space z axis through each parent's reference
    /// transform: the parents of this face's layers never rotate.
    FacePose layered(const FacePose &from, const FacePose &to, float weight) const;

    /// The triangles of `pose` that are drawn, three corners each, in pixels
    /// of the picture.
    QList<QPointF> draw(const FacePose &pose) const;
    /// The same, for the triangles with a corner skinned to one of `bones`.
    QList<QPointF> draw(const FacePose &pose, const QList<int> &bones) const;

private:
    struct Morph
    {
        QList<int> vertices;
        QList<QVector3D> deltas;
    };

    struct Influence
    {
        int bone{-1};
        float weight{0.0F};
    };

    FaceRig() = default;

    /// `draw`, for every triangle when `bones` is null.
    QList<QPointF> drawTriangles(const FacePose &pose, const QList<int> *bones) const;

    QStringList m_names;
    QList<int> m_parents;
    QList<BoneTransform> m_reference;
    /// The inverse of each bone's reference matrix in component space.
    QList<QMatrix4x4> m_unbind;
    /// For each bone, the component space depth a translation in its parent's
    /// space reaches is the dot product with this row.
    QList<QVector3D> m_depthRows;
    /// For each bone, the translation in its parent's space that moves it one
    /// unit along the component space depth axis and nowhere else.
    QList<QVector3D> m_depthSteps;

    QList<QVector3D> m_positions;
    QList<QList<Influence>> m_influences;
    QList<int> m_triangles;
    QHash<QString, Morph> m_morphs;

    QHash<QString, FaceClip> m_clips;
    QString m_baseAnimation;
    double m_baseRate{1.0};
    double m_blendIn{0.0};
    double m_blendOut{0.0};
    QVariantMap m_inputs;
    QString m_blendInput;
    QList<BoneModifier> m_modifiers;

    QSize m_pictureSize;
    double m_pictureLeft{0.0};
    double m_pictureRight{1.0};
    double m_pictureTop{0.0};
    double m_pictureBottom{1.0};
    double m_near{0.0};
    double m_far{0.0};
};

} // namespace Kerfur

#endif // KERFUR_FACERIG_H
