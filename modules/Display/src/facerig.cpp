// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "facerig.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Kerfur {

namespace {

// Two keys closer than this are the same key: far below what one pixel of
// the picture can show.
constexpr float sameKey{1e-6F};

QVector3D dividedBy(const QVector3D &value, const QVector3D &divisor)
{
    // A zero scale has no inverse; the engine treats it as zero as well.
    const auto safe = [](float numerator, float denominator) {
        return std::abs(denominator) > std::numeric_limits<float>::epsilon() ? numerator / denominator : 0.0F;
    };
    return QVector3D{safe(value.x(), divisor.x()), safe(value.y(), divisor.y()), safe(value.z(), divisor.z())};
}

// Readers of the rig file. Each one fails rather than guessing: a wrong
// number in a rig is a face drawn wrong, quietly.
//
// A QJsonArray is copied with `=` throughout: braces pick the
// initializer_list constructor and wrap the array in another one.

bool readNumber(const QJsonValue &value, double *out)
{
    if (!value.isDouble() || !std::isfinite(value.toDouble())) {
        return false;
    }
    *out = value.toDouble();
    return true;
}

bool readVector(const QJsonValue &value, QVector3D *out)
{
    const QJsonArray array = value.toArray();
    if (!value.isArray() || array.size() != 3) {
        return false;
    }
    double c[3]{};
    for (qsizetype i{0}; i < 3; ++i) {
        if (!readNumber(array.at(i), &c[i])) {
            return false;
        }
    }
    *out = QVector3D{static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])};
    return true;
}

// [x, y, z, w], normalised.
bool readQuaternion(const QJsonValue &value, QQuaternion *out)
{
    const QJsonArray array = value.toArray();
    if (!value.isArray() || array.size() != 4) {
        return false;
    }
    double c[4]{};
    for (qsizetype i{0}; i < 4; ++i) {
        if (!readNumber(array.at(i), &c[i])) {
            return false;
        }
    }
    const QQuaternion q{static_cast<float>(c[3]), static_cast<float>(c[0]), static_cast<float>(c[1]),
                        static_cast<float>(c[2])};
    if (q.length() < 0.5F) {
        return false;
    }
    *out = q.normalized();
    return true;
}

bool readMode(const QJsonValue &value, BoneModifier::Mode *out)
{
    const QString name{value.toString()};
    if (name == QLatin1String("ignore")) {
        *out = BoneModifier::Mode::Ignore;
    } else if (name == QLatin1String("replace")) {
        *out = BoneModifier::Mode::Replace;
    } else if (name == QLatin1String("additive")) {
        *out = BoneModifier::Mode::Additive;
    } else {
        return false;
    }
    return true;
}

bool readSpace(const QJsonValue &value, BoneModifier::Space *out)
{
    const QString name{value.toString()};
    if (name == QLatin1String("component")) {
        *out = BoneModifier::Space::Component;
    } else if (name == QLatin1String("parent")) {
        *out = BoneModifier::Space::Parent;
    } else {
        return false;
    }
    return true;
}

bool fail(QString *error, const QString &message)
{
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

// The spans of time in which `clip` changes the pose, merged where they meet.
QList<std::pair<double, double>> changesOf(const FaceClip &clip)
{
    QList<std::pair<double, double>> spans;
    if (clip.frames > 1 && clip.length > 0.0) {
        const double step{clip.length / (clip.frames - 1)};
        for (int k{0}; k + 1 < clip.frames; ++k) {
            bool moves{false};
            for (const FaceClip::Track &track : clip.tracks) {
                const auto differs = [k](const auto &keys, const auto &distance) {
                    return keys.size() > 1 && distance(keys.at(k), keys.at(k + 1)) > sameKey;
                };
                const auto vectorDistance = [](const QVector3D &a, const QVector3D &b) { return (a - b).length(); };
                const auto rotationDistance = [](const QQuaternion &a, const QQuaternion &b) {
                    return 1.0F - std::abs(QQuaternion::dotProduct(a, b));
                };
                if (differs(track.translation, vectorDistance) || differs(track.rotation, rotationDistance)
                    || differs(track.scale, vectorDistance)) {
                    moves = true;
                    break;
                }
            }
            if (moves) {
                spans.append({k * step, (k + 1) * step});
            }
        }
    }
    for (const QList<QPointF> &keys : clip.curves) {
        for (qsizetype k{0}; k + 1 < keys.size(); ++k) {
            if (std::abs(keys.at(k).y() - keys.at(k + 1).y()) > sameKey) {
                spans.append({keys.at(k).x(), keys.at(k + 1).x()});
            }
        }
    }
    std::sort(spans.begin(), spans.end());
    QList<std::pair<double, double>> merged;
    for (const auto &span : spans) {
        if (!merged.isEmpty() && span.first <= merged.last().second) {
            merged.last().second = std::max(merged.last().second, span.second);
        } else {
            merged.append(span);
        }
    }
    return merged;
}

bool readClip(const QJsonObject &json, const FaceRig &rig, FaceClip *out, QString *error)
{
    FaceClip clip;
    double frames{0.0};
    if (!readNumber(json.value(QLatin1String("length")), &clip.length) || clip.length < 0.0
        || !readNumber(json.value(QLatin1String("frames")), &frames) || frames < 1.0
        || frames != std::floor(frames) || frames > 1e6) {
        return fail(error, QStringLiteral("needs a length of at least 0 and a whole number of frames"));
    }
    clip.frames = static_cast<int>(frames);
    if (clip.frames > 1 && clip.length <= 0.0) {
        return fail(error, QStringLiteral("has several frames and no length"));
    }

    const QJsonObject tracks{json.value(QLatin1String("tracks")).toObject()};
    for (auto it{tracks.begin()}; it != tracks.end(); ++it) {
        FaceClip::Track track;
        track.bone = rig.boneIndex(it.key());
        if (track.bone < 0) {
            return fail(error, QStringLiteral("moves %1, which the rig lacks").arg(it.key()));
        }
        const QJsonObject channels{it.value().toObject()};
        const auto keyCountFits = [&clip](qsizetype count) { return count == 1 || count == clip.frames; };
        for (const QLatin1String name : {QLatin1String("translation"), QLatin1String("scale")}) {
            if (!channels.contains(name)) {
                continue;
            }
            const QJsonArray keys = channels.value(name).toArray();
            if (!keyCountFits(keys.size())) {
                return fail(error, QStringLiteral("has %1 %2 keys for %3").arg(keys.size()).arg(name, it.key()));
            }
            QList<QVector3D> &out{name == QLatin1String("scale") ? track.scale : track.translation};
            for (const QJsonValue &key : keys) {
                QVector3D value;
                if (!readVector(key, &value)) {
                    return fail(error, QStringLiteral("has a bad %1 key for %2").arg(name, it.key()));
                }
                out.append(value);
            }
        }
        if (channels.contains(QLatin1String("rotation"))) {
            const QJsonArray keys = channels.value(QLatin1String("rotation")).toArray();
            if (!keyCountFits(keys.size())) {
                return fail(error, QStringLiteral("has %1 rotation keys for %2").arg(keys.size()).arg(it.key()));
            }
            for (const QJsonValue &key : keys) {
                QQuaternion value;
                if (!readQuaternion(key, &value)) {
                    return fail(error, QStringLiteral("has a bad rotation key for %1").arg(it.key()));
                }
                track.rotation.append(value);
            }
        }
        clip.tracks.append(track);
    }

    const QJsonObject curves{json.value(QLatin1String("curves")).toObject()};
    for (auto it{curves.begin()}; it != curves.end(); ++it) {
        QList<QPointF> keys;
        for (const QJsonValue &key : it.value().toArray()) {
            const QJsonArray pair = key.toArray();
            double time{0.0};
            double value{0.0};
            if (pair.size() != 2 || !readNumber(pair.at(0), &time) || !readNumber(pair.at(1), &value)
                || (!keys.isEmpty() && time < keys.last().x())) {
                return fail(error, QStringLiteral("has a bad key on curve %1").arg(it.key()));
            }
            keys.append(QPointF{time, value});
        }
        if (keys.isEmpty()) {
            return fail(error, QStringLiteral("has no keys on curve %1").arg(it.key()));
        }
        clip.curves.insert(it.key(), keys);
    }

    clip.changes = changesOf(clip);
    *out = clip;
    return true;
}

} // namespace

BoneTransform composed(const BoneTransform &local, const BoneTransform &parent)
{
    return BoneTransform{parent.rotation.rotatedVector(parent.scale * local.translation) + parent.translation,
                         parent.rotation * local.rotation, parent.scale * local.scale};
}

BoneTransform relativeTo(const BoneTransform &transform, const BoneTransform &parent)
{
    const QQuaternion inverse{parent.rotation.conjugated()};
    return BoneTransform{dividedBy(inverse.rotatedVector(transform.translation - parent.translation), parent.scale),
                         inverse * transform.rotation, dividedBy(transform.scale, parent.scale)};
}

BoneTransform blended(const BoneTransform &from, const BoneTransform &to, float weight)
{
    if (weight <= 0.0F) {
        return from;
    }
    if (weight >= 1.0F) {
        return to;
    }
    return BoneTransform{from.translation + (to.translation - from.translation) * weight,
                         QQuaternion::nlerp(from.rotation, to.rotation, weight),
                         from.scale + (to.scale - from.scale) * weight};
}

QMatrix4x4 matrixOf(const BoneTransform &transform)
{
    QMatrix4x4 matrix;
    matrix.translate(transform.translation);
    matrix.rotate(transform.rotation);
    matrix.scale(transform.scale);
    return matrix;
}

FacePose blended(const FacePose &from, const FacePose &to, float weight)
{
    FacePose out{from};
    for (qsizetype i{0}; i < out.bones.size() && i < to.bones.size(); ++i) {
        out.bones[i] = blended(from.bones.at(i), to.bones.at(i), weight);
    }
    for (auto it{to.curves.begin()}; it != to.curves.end(); ++it) {
        const float start{from.curves.value(it.key(), 0.0F)};
        out.curves.insert(it.key(), start + (it.value() - start) * weight);
    }
    for (auto it{from.curves.begin()}; it != from.curves.end(); ++it) {
        if (!to.curves.contains(it.key())) {
            out.curves.insert(it.key(), it.value() * (1.0F - weight));
        }
    }
    return out;
}

void FaceClip::sampleInto(FacePose &pose, double time) const
{
    double position{0.0};
    if (frames > 1 && length > 0.0) {
        position = std::clamp(time / length, 0.0, 1.0) * (frames - 1);
    }
    const int key{std::min(static_cast<int>(std::floor(position)), std::max(0, frames - 2))};
    const float within{static_cast<float>(position - key)};
    const auto at = [key, within](const auto &keys, const auto &mix) {
        return keys.size() == 1 ? keys.first() : mix(keys.at(key), keys.at(key + 1), within);
    };
    const auto mixVector = [](const QVector3D &a, const QVector3D &b, float t) { return a + (b - a) * t; };
    const auto mixRotation = [](const QQuaternion &a, const QQuaternion &b, float t) {
        return QQuaternion::nlerp(a, b, t);
    };
    for (const Track &track : tracks) {
        if (track.bone < 0 || track.bone >= pose.bones.size()) {
            continue;
        }
        BoneTransform &bone{pose.bones[track.bone]};
        if (!track.translation.isEmpty()) {
            bone.translation = at(track.translation, mixVector);
        }
        if (!track.rotation.isEmpty()) {
            bone.rotation = at(track.rotation, mixRotation);
        }
        if (!track.scale.isEmpty()) {
            bone.scale = at(track.scale, mixVector);
        }
    }
    for (auto it{curves.begin()}; it != curves.end(); ++it) {
        const QList<QPointF> &keys{it.value()};
        double value{keys.last().y()};
        if (time <= keys.first().x()) {
            value = keys.first().y();
        } else {
            for (qsizetype k{0}; k + 1 < keys.size(); ++k) {
                if (time <= keys.at(k + 1).x()) {
                    const double span{keys.at(k + 1).x() - keys.at(k).x()};
                    const double t{span > 0.0 ? (time - keys.at(k).x()) / span : 1.0};
                    value = keys.at(k).y() + (keys.at(k + 1).y() - keys.at(k).y()) * t;
                    break;
                }
            }
        }
        pose.curves.insert(it.key(), static_cast<float>(value));
    }
}

double FaceClip::untilChange(double time, bool loop) const
{
    constexpr double never{std::numeric_limits<double>::infinity()};
    if (changes.isEmpty()) {
        return never;
    }
    for (const auto &span : changes) {
        if (time < span.first) {
            return span.first - time;
        }
        if (time < span.second) {
            return 0.0;
        }
    }
    if (!loop || length <= 0.0) {
        return never;
    }
    return length - time + changes.first().first;
}

std::optional<FaceRig> FaceRig::fromJson(const QJsonObject &json, QString *error)
{
    FaceRig rig;
    const auto refuse = [error](const QString &message) {
        fail(error, message);
        return std::optional<FaceRig>{};
    };

    // Bones, parents first.
    const QJsonArray bones = json.value(QLatin1String("bones")).toArray();
    if (bones.isEmpty()) {
        return refuse(QStringLiteral("the rig has no bones"));
    }
    for (const QJsonValue &value : bones) {
        const QJsonObject bone{value.toObject()};
        const QString name{bone.value(QLatin1String("name")).toString()};
        double parent{0.0};
        BoneTransform reference;
        if (name.isEmpty() || rig.m_names.contains(name)) {
            return refuse(QStringLiteral("bone %1 is unnamed or named twice").arg(rig.m_names.size()));
        }
        if (!readNumber(bone.value(QLatin1String("parent")), &parent) || parent != std::floor(parent)
            || parent < -1.0 || parent >= static_cast<double>(rig.m_names.size())) {
            return refuse(QStringLiteral("bone %1 does not name an earlier bone as its parent").arg(name));
        }
        if (!readVector(bone.value(QLatin1String("translation")), &reference.translation)
            || !readQuaternion(bone.value(QLatin1String("rotation")), &reference.rotation)
            || !readVector(bone.value(QLatin1String("scale")), &reference.scale)) {
            return refuse(QStringLiteral("bone %1 has a bad reference transform").arg(name));
        }
        rig.m_names.append(name);
        rig.m_parents.append(static_cast<int>(parent));
        rig.m_reference.append(reference);
    }
    for (const BoneTransform &transform : rig.componentTransforms(rig.referencePose())) {
        bool invertible{false};
        rig.m_unbind.append(matrixOf(transform).inverted(&invertible));
        if (!invertible) {
            return refuse(QStringLiteral("a bone's reference transform has no inverse"));
        }
    }
    // A translation `t` in the parent's space lands at R S t in component
    // space, so its depth is the z row of R S, and (R S)^-1 z moves it in
    // depth alone. The two dot to 1.
    {
        const QList<BoneTransform> component{rig.componentTransforms(rig.referencePose())};
        const QVector3D depthAxis{0.0F, 0.0F, 1.0F};
        for (qsizetype bone{0}; bone < rig.m_parents.size(); ++bone) {
            const int parent{rig.m_parents.at(bone)};
            const QMatrix4x4 frame{parent < 0 ? QMatrix4x4{} : matrixOf(component.at(parent))};
            rig.m_depthRows.append(QVector3D{frame.mapVector(QVector3D{1.0F, 0.0F, 0.0F}).z(),
                                             frame.mapVector(QVector3D{0.0F, 1.0F, 0.0F}).z(),
                                             frame.mapVector(depthAxis).z()});
            // Every reference matrix inverted above, so the parent's does too.
            rig.m_depthSteps.append(frame.inverted().mapVector(depthAxis));
        }
    }

    // The mesh.
    const QJsonObject mesh{json.value(QLatin1String("mesh")).toObject()};
    const QJsonArray positions = mesh.value(QLatin1String("positions")).toArray();
    const QJsonArray influences = mesh.value(QLatin1String("influences")).toArray();
    if (positions.isEmpty() || influences.size() != positions.size()) {
        return refuse(QStringLiteral("the mesh needs one set of influences per vertex"));
    }
    for (qsizetype v{0}; v < positions.size(); ++v) {
        QVector3D position;
        if (!readVector(positions.at(v), &position)) {
            return refuse(QStringLiteral("vertex %1 has a bad position").arg(v));
        }
        QList<Influence> list;
        float total{0.0F};
        for (const QJsonValue &pair : influences.at(v).toArray()) {
            const QJsonArray entry = pair.toArray();
            double bone{0.0};
            double weight{0.0};
            if (entry.size() != 2 || !readNumber(entry.at(0), &bone) || bone != std::floor(bone) || bone < 0.0
                || bone >= static_cast<double>(rig.m_names.size()) || !readNumber(entry.at(1), &weight)
                || weight < 0.0) {
                return refuse(QStringLiteral("vertex %1 has a bad influence").arg(v));
            }
            list.append(Influence{static_cast<int>(bone), static_cast<float>(weight)});
            total += static_cast<float>(weight);
        }
        if (total <= 0.0F) {
            return refuse(QStringLiteral("vertex %1 is bound to no bone").arg(v));
        }
        for (Influence &influence : list) {
            influence.weight /= total;
        }
        rig.m_positions.append(position);
        rig.m_influences.append(list);
    }
    const QJsonArray triangles = mesh.value(QLatin1String("triangles")).toArray();
    if (triangles.isEmpty() || triangles.size() % 3 != 0) {
        return refuse(QStringLiteral("the mesh's triangles are not corners in threes"));
    }
    for (const QJsonValue &corner : triangles) {
        double index{0.0};
        if (!readNumber(corner, &index) || index != std::floor(index) || index < 0.0
            || index >= static_cast<double>(rig.m_positions.size())) {
            return refuse(QStringLiteral("a triangle names a vertex the mesh lacks"));
        }
        rig.m_triangles.append(static_cast<int>(index));
    }
    const QJsonObject morphs{mesh.value(QLatin1String("morphs")).toObject()};
    for (auto it{morphs.begin()}; it != morphs.end(); ++it) {
        const QJsonObject target{it.value().toObject()};
        const QJsonArray vertices = target.value(QLatin1String("vertices")).toArray();
        const QJsonArray deltas = target.value(QLatin1String("deltas")).toArray();
        Morph morph;
        if (vertices.size() != deltas.size()) {
            return refuse(QStringLiteral("morph %1 needs one delta per vertex").arg(it.key()));
        }
        for (qsizetype k{0}; k < vertices.size(); ++k) {
            double index{0.0};
            QVector3D delta;
            if (!readNumber(vertices.at(k), &index) || index != std::floor(index) || index < 0.0
                || index >= static_cast<double>(rig.m_positions.size()) || !readVector(deltas.at(k), &delta)) {
                return refuse(QStringLiteral("morph %1 has a bad vertex").arg(it.key()));
            }
            morph.vertices.append(static_cast<int>(index));
            morph.deltas.append(delta);
        }
        rig.m_morphs.insert(it.key(), morph);
    }

    // What the picture shows, and which depths are drawn.
    const QJsonObject picture{json.value(QLatin1String("picture")).toObject()};
    double width{0.0};
    double height{0.0};
    if (!readNumber(picture.value(QLatin1String("width")), &width) || width < 1.0 || width > 4096.0
        || width != std::floor(width) || !readNumber(picture.value(QLatin1String("height")), &height)
        || height < 1.0 || height > 4096.0 || height != std::floor(height)
        || !readNumber(picture.value(QLatin1String("left")), &rig.m_pictureLeft)
        || !readNumber(picture.value(QLatin1String("right")), &rig.m_pictureRight)
        || !readNumber(picture.value(QLatin1String("top")), &rig.m_pictureTop)
        || !readNumber(picture.value(QLatin1String("bottom")), &rig.m_pictureBottom)
        || rig.m_pictureLeft == rig.m_pictureRight || rig.m_pictureTop == rig.m_pictureBottom) {
        return refuse(QStringLiteral("the picture needs a whole size and a span on both axes"));
    }
    rig.m_pictureSize = QSize{static_cast<int>(width), static_cast<int>(height)};
    const QJsonObject layers{json.value(QLatin1String("layers")).toObject()};
    if (!readNumber(layers.value(QLatin1String("near")), &rig.m_near)
        || !readNumber(layers.value(QLatin1String("far")), &rig.m_far) || rig.m_near <= rig.m_far) {
        return refuse(QStringLiteral("the drawn layers need a near depth beyond the far one"));
    }

    // Animations, then the graph and the montage that refer to them.
    if (!rig.addAnimations(json, error)) {
        return std::nullopt;
    }

    const QJsonObject inputs{json.value(QLatin1String("inputs")).toObject()};
    for (auto it{inputs.begin()}; it != inputs.end(); ++it) {
        double number{0.0};
        QVector3D vector;
        if (readNumber(it.value(), &number)) {
            rig.m_inputs.insert(it.key(), number);
        } else if (readVector(it.value(), &vector)) {
            rig.m_inputs.insert(it.key(), QVariant::fromValue(vector));
        } else {
            return refuse(QStringLiteral("input %1 is neither a number nor a vector").arg(it.key()));
        }
    }

    const QJsonObject graph{json.value(QLatin1String("graph")).toObject()};
    rig.m_baseAnimation = graph.value(QLatin1String("base")).toString();
    if (!rig.m_baseAnimation.isEmpty() && rig.clip(rig.m_baseAnimation) == nullptr) {
        return refuse(QStringLiteral("the graph loops %1, which the rig lacks").arg(rig.m_baseAnimation));
    }
    if (graph.contains(QLatin1String("baseRate"))
        && !readNumber(graph.value(QLatin1String("baseRate")), &rig.m_baseRate)) {
        return refuse(QStringLiteral("the graph's base rate is not a number"));
    }
    const QJsonObject blend{graph.value(QLatin1String("blend")).toObject()};
    rig.m_blendInput = blend.value(QLatin1String("alphaInput")).toString();
    if (!rig.m_blendInput.isEmpty() && rig.m_inputs.value(rig.m_blendInput).typeId() != QMetaType::Double) {
        return refuse(QStringLiteral("the graph blends by %1, which is no number input").arg(rig.m_blendInput));
    }
    for (const QJsonValue &value : blend.value(QLatin1String("modifiers")).toArray()) {
        const QJsonObject entry{value.toObject()};
        BoneModifier modifier;
        modifier.bone = rig.boneIndex(entry.value(QLatin1String("bone")).toString());
        modifier.translationInput = entry.value(QLatin1String("translationInput")).toString();
        if (modifier.bone < 0 || !readVector(entry.value(QLatin1String("translation")), &modifier.translation)
            || !readMode(entry.value(QLatin1String("translationMode")), &modifier.translationMode)
            || !readSpace(entry.value(QLatin1String("translationSpace")), &modifier.translationSpace)
            || !readQuaternion(entry.value(QLatin1String("rotation")), &modifier.rotation)
            || !readMode(entry.value(QLatin1String("rotationMode")), &modifier.rotationMode)
            || !readSpace(entry.value(QLatin1String("rotationSpace")), &modifier.rotationSpace)
            || !readVector(entry.value(QLatin1String("scale")), &modifier.scale)
            || !readMode(entry.value(QLatin1String("scaleMode")), &modifier.scaleMode)
            || !readSpace(entry.value(QLatin1String("scaleSpace")), &modifier.scaleSpace)) {
            return refuse(QStringLiteral("modifier %1 of the graph is malformed").arg(rig.m_modifiers.size()));
        }
        if (!modifier.translationInput.isEmpty()
            && rig.m_inputs.value(modifier.translationInput).typeId() != QMetaType::QVector3D) {
            return refuse(QStringLiteral("modifier %1 reads %2, which is no vector input")
                              .arg(rig.m_modifiers.size())
                              .arg(modifier.translationInput));
        }
        rig.m_modifiers.append(modifier);
    }

    const QJsonObject montage{json.value(QLatin1String("montage")).toObject()};
    if (!readNumber(montage.value(QLatin1String("blendIn")), &rig.m_blendIn) || rig.m_blendIn < 0.0
        || !readNumber(montage.value(QLatin1String("blendOut")), &rig.m_blendOut) || rig.m_blendOut < 0.0) {
        return refuse(QStringLiteral("the montage needs blend times of at least 0"));
    }
    return rig;
}

bool FaceRig::addAnimations(const QJsonObject &json, QString *error)
{
    QHash<QString, FaceClip> added;
    const QJsonObject animations{json.value(QLatin1String("animations")).toObject()};
    for (auto it{animations.begin()}; it != animations.end(); ++it) {
        FaceClip clip;
        QString reason;
        if (it.key().isEmpty() || !readClip(it.value().toObject(), *this, &clip, &reason)) {
            return fail(error, QStringLiteral("animation %1 %2").arg(it.key(), reason));
        }
        added.insert(it.key(), clip);
    }
    m_clips.insert(added);
    return true;
}

QStringList FaceRig::animationNames() const
{
    QStringList names{m_clips.keys()};
    names.sort();
    return names;
}

const FaceClip *FaceRig::clip(const QString &name) const
{
    const auto it{m_clips.constFind(name)};
    return it == m_clips.constEnd() ? nullptr : &it.value();
}

QVector3D FaceRig::pictureOffset(const QPointF &pixels) const
{
    const double across{(m_pictureRight - m_pictureLeft) / m_pictureSize.width()};
    const double down{(m_pictureBottom - m_pictureTop) / m_pictureSize.height()};
    return QVector3D{static_cast<float>(pixels.x() * across), static_cast<float>(pixels.y() * down), 0.0F};
}

QPointF FaceRig::picturePoint(const QVector3D &component) const
{
    const double across{m_pictureSize.width() / (m_pictureRight - m_pictureLeft)};
    const double down{m_pictureSize.height() / (m_pictureBottom - m_pictureTop)};
    return QPointF{(component.x() - m_pictureLeft) * across, (component.y() - m_pictureTop) * down};
}

FacePose FaceRig::referencePose() const
{
    return FacePose{m_reference, {}};
}

QList<BoneTransform> FaceRig::componentTransforms(const FacePose &pose) const
{
    QList<BoneTransform> out;
    out.reserve(pose.bones.size());
    for (qsizetype i{0}; i < pose.bones.size(); ++i) {
        const int parent{m_parents.value(i, -1)};
        out.append(parent < 0 ? pose.bones.at(i) : composed(pose.bones.at(i), out.at(parent)));
    }
    return out;
}

void FaceRig::modify(FacePose &pose, const BoneModifier &modifier, const QVector3D &translation) const
{
    if (modifier.bone < 0 || modifier.bone >= pose.bones.size()) {
        return;
    }
    const QList<BoneTransform> component{componentTransforms(pose)};
    const int parentIndex{m_parents.at(modifier.bone)};
    const BoneTransform parent{parentIndex < 0 ? BoneTransform{} : component.at(parentIndex)};
    BoneTransform bone{component.at(modifier.bone)};

    // Each part is changed in its own space, and the bone is back in
    // component space between two parts.
    const auto change = [&bone, &parent](BoneModifier::Space space, const auto &edit) {
        if (space == BoneModifier::Space::Parent) {
            BoneTransform local{relativeTo(bone, parent)};
            edit(local);
            bone = composed(local, parent);
        } else {
            edit(bone);
        }
    };
    using Mode = BoneModifier::Mode;
    if (modifier.scaleMode != Mode::Ignore) {
        change(modifier.scaleSpace, [&modifier](BoneTransform &t) {
            t.scale = modifier.scaleMode == Mode::Replace ? modifier.scale : t.scale * modifier.scale;
        });
    }
    if (modifier.rotationMode != Mode::Ignore) {
        change(modifier.rotationSpace, [&modifier](BoneTransform &t) {
            t.rotation = modifier.rotationMode == Mode::Replace ? modifier.rotation
                                                                : (modifier.rotation * t.rotation).normalized();
        });
    }
    if (modifier.translationMode != Mode::Ignore) {
        change(modifier.translationSpace, [&modifier, &translation](BoneTransform &t) {
            t.translation = modifier.translationMode == Mode::Replace ? translation : t.translation + translation;
        });
    }
    pose.bones[modifier.bone] = parentIndex < 0 ? bone : relativeTo(bone, parent);
}

void FaceRig::offset(FacePose &pose, int bone, const QVector3D &offset) const
{
    BoneModifier modifier;
    modifier.bone = bone;
    modifier.translationMode = BoneModifier::Mode::Additive;
    modify(pose, modifier, offset);
}

FacePose FaceRig::evaluate(const FacePose &slot, const QVariantMap &inputs,
                           const QHash<int, QVector3D> &offsets) const
{
    FacePose pose{slot};
    const float alpha{m_blendInput.isEmpty() ? 0.0F
                                             : std::clamp(inputs.value(m_blendInput).toFloat(), 0.0F, 1.0F)};
    if (alpha > 0.0F && !m_modifiers.isEmpty()) {
        FacePose modified{slot};
        for (const BoneModifier &modifier : m_modifiers) {
            const QVector3D translation{modifier.translationInput.isEmpty()
                                            ? modifier.translation
                                            : inputs.value(modifier.translationInput).value<QVector3D>()};
            modify(modified, modifier, translation);
        }
        pose = blended(slot, modified, alpha);
    }
    for (auto it{offsets.begin()}; it != offsets.end(); ++it) {
        if (!it.value().isNull()) {
            offset(pose, it.key(), it.value());
        }
    }
    return pose;
}

FacePose FaceRig::layered(const FacePose &from, const FacePose &to, float weight) const
{
    FacePose pose{blended(from, to, weight)};
    if (weight <= 0.0F || weight >= 1.0F) {
        return pose;
    }
    const qsizetype count{std::min({pose.bones.size(), to.bones.size(), m_depthRows.size()})};
    for (qsizetype bone{0}; bone < count; ++bone) {
        QVector3D &translation{pose.bones[bone].translation};
        const float jump{
            QVector3D::dotProduct(m_depthRows.at(bone), to.bones.at(bone).translation - translation)};
        translation += m_depthSteps.at(bone) * jump;
    }
    return pose;
}

QList<QPointF> FaceRig::draw(const FacePose &pose) const
{
    return drawTriangles(pose, nullptr);
}

QList<QPointF> FaceRig::draw(const FacePose &pose, const QList<int> &bones) const
{
    return drawTriangles(pose, &bones);
}

QList<QPointF> FaceRig::drawTriangles(const FacePose &pose, const QList<int> *bones) const
{
    const QList<BoneTransform> component{componentTransforms(pose)};
    QList<QMatrix4x4> skin;
    skin.reserve(component.size());
    for (qsizetype i{0}; i < component.size(); ++i) {
        skin.append(matrixOf(component.at(i)) * m_unbind.at(i));
    }

    QList<QVector3D> rest{m_positions};
    for (auto it{pose.curves.begin()}; it != pose.curves.end(); ++it) {
        const auto morph{m_morphs.constFind(it.key())};
        if (morph == m_morphs.constEnd() || it.value() == 0.0F) {
            continue;
        }
        for (qsizetype k{0}; k < morph->vertices.size(); ++k) {
            rest[morph->vertices.at(k)] += morph->deltas.at(k) * it.value();
        }
    }

    QList<QVector3D> placed;
    placed.reserve(rest.size());
    for (qsizetype v{0}; v < rest.size(); ++v) {
        QVector3D position{};
        for (const Influence &influence : m_influences.at(v)) {
            position += skin.at(influence.bone).map(rest.at(v)) * influence.weight;
        }
        placed.append(position);
    }

    const auto skinnedToAsked = [this, bones](qsizetype vertex) {
        for (const Influence &influence : m_influences.at(vertex)) {
            if (influence.weight > 0.0F && bones->contains(influence.bone)) {
                return true;
            }
        }
        return false;
    };

    QList<QPointF> corners;
    corners.reserve(m_triangles.size());
    for (qsizetype t{0}; t + 2 < m_triangles.size(); t += 3) {
        if (bones != nullptr && !skinnedToAsked(m_triangles.at(t)) && !skinnedToAsked(m_triangles.at(t + 1))
            && !skinnedToAsked(m_triangles.at(t + 2))) {
            continue;
        }
        const QVector3D &a{placed.at(m_triangles.at(t))};
        const QVector3D &b{placed.at(m_triangles.at(t + 1))};
        const QVector3D &c{placed.at(m_triangles.at(t + 2))};
        const double depth{(a.z() + b.z() + c.z()) / 3.0};
        if (depth <= m_far || depth >= m_near) {
            continue;
        }
        for (const QVector3D *corner : {&a, &b, &c}) {
            corners.append(picturePoint(*corner));
        }
    }
    return corners;
}

} // namespace Kerfur
