// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "faceanimator.h"
#include "facerig.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

using namespace Kerfur;

namespace {

// Three bones under a root: `stack` carries a quad at depth 0 and another
// at depth -10, behind the far end of the drawn band; `mark` carries a quad
// at depth 0 that the morph `open` stretches. One unit is one pixel.
const QByteArray rigJson{R"({
    "picture": {"width": 100, "height": 50, "left": 0, "right": 100, "top": 0, "bottom": 50},
    "layers": {"near": 0.1, "far": -9.9},
    "bones": [
        {"name": "root", "parent": -1, "translation": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
        {"name": "stack", "parent": 0, "translation": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
        {"name": "mark", "parent": 0, "translation": [30, 30, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]}
    ],
    "mesh": {
        "positions": [
            [10, 10, 0], [20, 10, 0], [20, 20, 0], [10, 20, 0],
            [60, 10, -10], [70, 10, -10], [70, 20, -10], [60, 20, -10],
            [30, 30, 0], [40, 30, 0], [40, 40, 0], [30, 40, 0]
        ],
        "influences": [
            [[1, 1]], [[1, 1]], [[1, 1]], [[1, 1]],
            [[1, 1]], [[1, 1]], [[1, 1]], [[1, 1]],
            [[2, 1]], [[2, 1]], [[2, 1]], [[2, 1]]
        ],
        "triangles": [0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 8, 9, 10, 8, 10, 11],
        "morphs": {"open": {"vertices": [10], "deltas": [[0, 6, 0]]}}
    },
    "animations": {
        "lift": {"length": 1, "frames": 3,
                 "tracks": {"stack": {"translation": [[0, 0, 0], [0, 0, 5], [0, 0, 10]]}},
                 "curves": {"open": [[0, 0], [1, 1]]}},
        "step": {"length": 4, "frames": 5,
                 "tracks": {"stack": {"translation": [[0, 0, 0], [0, 0, 0], [0, 0, 0], [0, 0, 10], [0, 0, 10]]}},
                 "curves": {}},
        "hold": {"length": 0, "frames": 1, "tracks": {"stack": {"translation": [[0, 0, 10]]}}, "curves": {}}
    },
    "montage": {"blendIn": 0.1, "blendOut": 0.1, "sections": ["lift"]},
    "graph": {"base": "", "slot": "DefaultSlot", "baseRate": 1,
              "blend": {"alphaInput": "angry", "modifiers": [
                  {"bone": "mark", "translation": [0, 0, 0], "translationMode": "additive",
                   "translationSpace": "component", "translationInput": "eye",
                   "rotation": [0, 0, 0, 1], "rotationMode": "ignore", "rotationSpace": "component",
                   "scale": [1, 1, 1], "scaleMode": "ignore", "scaleSpace": "component"}]}},
    "inputs": {"angry": 0, "eye": [0, 0, 0]}
})"};

constexpr double never{std::numeric_limits<double>::infinity()};

QJsonObject rigObject()
{
    return QJsonDocument::fromJson(rigJson).object();
}

FaceRig loadRig()
{
    QString error;
    std::optional<FaceRig> rig{FaceRig::fromJson(rigObject(), &error)};
    if (!rig) {
        qFatal("the test rig does not load: %s", qPrintable(error));
    }
    return *rig;
}

// The left edge of the drawn triangles whose corners all lie within
// [from, to) across, or -1 when none do.
double leftEdgeWithin(const QList<QPointF> &corners, double from, double to)
{
    double left{-1.0};
    for (qsizetype t{0}; t + 2 < corners.size(); t += 3) {
        bool inside{true};
        double lowest{std::numeric_limits<double>::max()};
        for (qsizetype k{t}; k < t + 3; ++k) {
            inside = inside && corners.at(k).x() >= from && corners.at(k).x() < to;
            lowest = std::min(lowest, corners.at(k).x());
        }
        if (inside) {
            left = left < 0.0 ? lowest : std::min(left, lowest);
        }
    }
    return left;
}

float stackDepth(const FacePose &pose)
{
    return pose.bones.at(1).translation.z();
}

// `json` with one part replaced by `edit`.
QJsonObject edited(const std::function<void(QJsonObject &)> &edit)
{
    QJsonObject json{rigObject()};
    edit(json);
    return json;
}

// The test rig with one more layer on its own bone: `lid` carries a quad at
// depth 10, in front of the band, and the looping `wink` brings it to depth 0
// while it moves the stack, and the front quad with it, out of the band
// forward. The two move in opposite directions, as the face's own winks do.
FaceRig winkingRig()
{
    const QJsonObject json{edited([](QJsonObject &json) {
        QJsonArray bones = json.value(QStringLiteral("bones")).toArray();
        bones.append(QJsonDocument::fromJson(R"({"name": "lid", "parent": 0, "translation": [0, 0, 0],
            "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]})").object());
        json.insert(QStringLiteral("bones"), bones);

        QJsonObject mesh{json.value(QStringLiteral("mesh")).toObject()};
        QJsonArray positions = mesh.value(QStringLiteral("positions")).toArray();
        QJsonArray influences = mesh.value(QStringLiteral("influences")).toArray();
        QJsonArray triangles = mesh.value(QStringLiteral("triangles")).toArray();
        for (const QJsonValue &corner : QJsonDocument::fromJson("[[80, 10, 10], [90, 10, 10], [90, 20, 10], [80, 20, 10]]").array()) {
            positions.append(corner);
            influences.append(QJsonArray{QJsonArray{3, 1}});
        }
        for (const int index : {12, 13, 14, 12, 14, 15}) {
            triangles.append(index);
        }
        mesh.insert(QStringLiteral("positions"), positions);
        mesh.insert(QStringLiteral("influences"), influences);
        mesh.insert(QStringLiteral("triangles"), triangles);
        json.insert(QStringLiteral("mesh"), mesh);

        QJsonObject animations{json.value(QStringLiteral("animations")).toObject()};
        animations.insert(QStringLiteral("wink"), QJsonDocument::fromJson(R"({"length": 0, "frames": 1,
            "tracks": {"stack": {"translation": [[0, 0, 10]]}, "lid": {"translation": [[0, 0, -10]]}},
            "curves": {}})").object());
        json.insert(QStringLiteral("animations"), animations);
    })};
    QString error;
    std::optional<FaceRig> rig{FaceRig::fromJson(json, &error)};
    if (!rig) {
        qFatal("the winking rig does not load: %s", qPrintable(error));
    }
    return *rig;
}

// Whether the front quad or the lid is drawn: the eye of the winking rig.
bool showsTheEye(const QList<QPointF> &corners)
{
    return leftEdgeWithin(corners, 0.0, 25.0) >= 0.0 || leftEdgeWithin(corners, 80.0, 95.0) >= 0.0;
}

// The shipped face and its hand-made animations, read from the source tree.
std::optional<FaceRig> shippedFace(QString *error)
{
    const QString assets{QStringLiteral(KERFUR_SOURCE_DIR "/assets/face/")};
    QFile rigFile{assets + QStringLiteral("rig.json")};
    QFile clipsFile{assets + QStringLiteral("clips.json")};
    if (!rigFile.open(QIODevice::ReadOnly) || !clipsFile.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("the face files cannot be read");
        return std::nullopt;
    }
    std::optional<FaceRig> rig{FaceRig::fromJson(QJsonDocument::fromJson(rigFile.readAll()).object(), error)};
    if (rig && !rig->addAnimations(QJsonDocument::fromJson(clipsFile.readAll()).object(), error)) {
        return std::nullopt;
    }
    return rig;
}

// The bones of one eye of the shipped face: every eye_<shape>_<side> bone.
QList<int> eyeBones(const FaceRig &rig, QChar side)
{
    const QRegularExpression pattern{QStringLiteral("^eye_[a-z]+_%1$").arg(side)};
    QList<int> bones;
    for (int bone{0}; bone < rig.boneCount(); ++bone) {
        if (pattern.match(rig.boneName(bone)).hasMatch()) {
            bones.append(bone);
        }
    }
    return bones;
}

} // namespace

/// The face rig and its animator: a rig file is read whole or refused, poses
/// are sampled, blended and drawn as the engine the face comes from does, and
/// the animator reports when the face next moves.
class TestFaceRig : public QObject
{
    Q_OBJECT

private slots:
    void loadsAConsistentRig();
    void refusesAnInconsistentRig_data();
    void refusesAnInconsistentRig();
    void drawsOnlyTheLayerInsideTheBand();
    void switchesLayerAsTheStackMoves();
    void mapsThePictureSpan();
    void interpolatesKeysAndCurves();
    void morphsByCurve();
    void composesAndRelatesTransforms();
    void findsWhereAClipChanges();
    void blendsInAndOutALoopingMontage();
    void endsAMontageOnItsTiming();
    void blendsOthersOutForANewMontage();
    void swapsLayersAtOnceWhileBlending();
    void finishesBlendingInBeforeAStop();
    void stopsAMontageAtFullWeightAtOnce();
    void drawsOnlyTheTrianglesOfTheBonesAsked();
    void neverEmptiesAnEyeOfTheShippedFace();
    void sleepsUntilTheBaseMovesAgain();
    void appliesTheBlendedBranchByItsInput();
    void offsetsABoneOnTop();
    void addsAnimationsOnlyWhenAllAreConsistent();
};

void TestFaceRig::loadsAConsistentRig()
{
    QString error;
    const std::optional<FaceRig> rig{FaceRig::fromJson(rigObject(), &error)};
    QVERIFY2(rig.has_value(), qPrintable(error));
    QCOMPARE(rig->boneCount(), 3);
    QCOMPARE(rig->boneIndex(QStringLiteral("mark")), 2);
    QCOMPARE(rig->animationNames(), (QStringList{QStringLiteral("hold"), QStringLiteral("lift"), QStringLiteral("step")}));
    QCOMPARE(rig->pictureSize(), QSize(100, 50));
    QCOMPARE(rig->montageBlendIn(), 0.1);
    QCOMPARE(rig->defaultInputs().value(QStringLiteral("eye")).value<QVector3D>(), QVector3D{});
}

void TestFaceRig::refusesAnInconsistentRig_data()
{
    QTest::addColumn<QJsonObject>("json");

    QTest::newRow("no bones") << edited([](QJsonObject &json) { json.remove(QStringLiteral("bones")); });
    QTest::newRow("parent after child") << edited([](QJsonObject &json) {
        QJsonArray bones = json.value(QStringLiteral("bones")).toArray();
        QJsonObject first{bones.at(0).toObject()};
        first.insert(QStringLiteral("parent"), 2);
        bones.replace(0, first);
        json.insert(QStringLiteral("bones"), bones);
    });
    QTest::newRow("triangle past the vertices") << edited([](QJsonObject &json) {
        QJsonObject mesh{json.value(QStringLiteral("mesh")).toObject()};
        QJsonArray triangles = mesh.value(QStringLiteral("triangles")).toArray();
        triangles.replace(0, 12);
        mesh.insert(QStringLiteral("triangles"), triangles);
        json.insert(QStringLiteral("mesh"), mesh);
    });
    QTest::newRow("influence on a missing bone") << edited([](QJsonObject &json) {
        QJsonObject mesh{json.value(QStringLiteral("mesh")).toObject()};
        QJsonArray influences = mesh.value(QStringLiteral("influences")).toArray();
        influences.replace(0, QJsonArray{QJsonArray{7, 1}});
        mesh.insert(QStringLiteral("influences"), influences);
        json.insert(QStringLiteral("mesh"), mesh);
    });
    QTest::newRow("track on a missing bone") << edited([](QJsonObject &json) {
        QJsonObject animations{json.value(QStringLiteral("animations")).toObject()};
        QJsonObject hold{animations.value(QStringLiteral("hold")).toObject()};
        hold.insert(QStringLiteral("tracks"), QJsonObject{{QStringLiteral("tail"), QJsonObject{}}});
        animations.insert(QStringLiteral("hold"), hold);
        json.insert(QStringLiteral("animations"), animations);
    });
    QTest::newRow("keys for some frames") << edited([](QJsonObject &json) {
        QJsonObject animations{json.value(QStringLiteral("animations")).toObject()};
        QJsonObject lift{animations.value(QStringLiteral("lift")).toObject()};
        lift.insert(QStringLiteral("frames"), 4);
        animations.insert(QStringLiteral("lift"), lift);
        json.insert(QStringLiteral("animations"), animations);
    });
    QTest::newRow("near behind far") << edited([](QJsonObject &json) {
        json.insert(QStringLiteral("layers"), QJsonObject{{QStringLiteral("near"), -10}, {QStringLiteral("far"), 0}});
    });
    QTest::newRow("base the rig lacks") << edited([](QJsonObject &json) {
        QJsonObject graph{json.value(QStringLiteral("graph")).toObject()};
        graph.insert(QStringLiteral("base"), QStringLiteral("purr"));
        json.insert(QStringLiteral("graph"), graph);
    });
    QTest::newRow("modifier reading a missing input") << edited([](QJsonObject &json) {
        QJsonObject inputs{json.value(QStringLiteral("inputs")).toObject()};
        inputs.remove(QStringLiteral("eye"));
        json.insert(QStringLiteral("inputs"), inputs);
    });
    QTest::newRow("unknown modifier space") << edited([](QJsonObject &json) {
        QJsonObject graph{json.value(QStringLiteral("graph")).toObject()};
        QJsonObject blend{graph.value(QStringLiteral("blend")).toObject()};
        QJsonArray modifiers = blend.value(QStringLiteral("modifiers")).toArray();
        QJsonObject modifier{modifiers.at(0).toObject()};
        modifier.insert(QStringLiteral("scaleSpace"), QStringLiteral("world"));
        modifiers.replace(0, modifier);
        blend.insert(QStringLiteral("modifiers"), modifiers);
        graph.insert(QStringLiteral("blend"), blend);
        json.insert(QStringLiteral("graph"), graph);
    });
}

void TestFaceRig::refusesAnInconsistentRig()
{
    QFETCH(QJsonObject, json);
    QString error;
    QVERIFY(!FaceRig::fromJson(json, &error).has_value());
    QVERIFY(!error.isEmpty());
}

void TestFaceRig::drawsOnlyTheLayerInsideTheBand()
{
    const FaceRig rig{loadRig()};
    const QList<QPointF> corners{rig.draw(rig.referencePose())};
    // The front quad and the mark, two triangles each; the back quad is
    // behind the far end of the band.
    QCOMPARE(corners.size(), 12);
    QCOMPARE(leftEdgeWithin(corners, 0.0, 25.0), 10.0);
    QCOMPARE(leftEdgeWithin(corners, 50.0, 80.0), -1.0);
}

void TestFaceRig::switchesLayerAsTheStackMoves()
{
    const FaceRig rig{loadRig()};
    FacePose pose{rig.referencePose()};
    rig.clip(QStringLiteral("lift"))->sampleInto(pose, 1.0);
    const QList<QPointF> corners{rig.draw(pose)};
    // The stack moved 10 towards the camera: the back quad is at depth 0
    // and the front one in front of the near end.
    QCOMPARE(leftEdgeWithin(corners, 0.0, 25.0), -1.0);
    QCOMPARE(leftEdgeWithin(corners, 50.0, 80.0), 60.0);
}

void TestFaceRig::mapsThePictureSpan()
{
    QJsonObject json{rigObject()};
    json.insert(QStringLiteral("picture"),
                QJsonObject{{QStringLiteral("width"), 50}, {QStringLiteral("height"), 25},
                            {QStringLiteral("left"), 100}, {QStringLiteral("right"), 0},
                            {QStringLiteral("top"), 0}, {QStringLiteral("bottom"), 50}});
    QString error;
    const std::optional<FaceRig> rig{FaceRig::fromJson(json, &error)};
    QVERIFY2(rig.has_value(), qPrintable(error));
    // Mirrored and halved: x 10 to 20 lands on pixels 45 to 40.
    const QList<QPointF> corners{rig->draw(rig->referencePose())};
    QCOMPARE(leftEdgeWithin(corners, 39.0, 46.0), 40.0);
    QCOMPARE(rig->pictureOffset(QPointF{1.0, 1.0}), (QVector3D{-2.0F, 2.0F, 0.0F}));
}

void TestFaceRig::interpolatesKeysAndCurves()
{
    const FaceRig rig{loadRig()};
    FacePose pose{rig.referencePose()};
    const FaceClip *lift{rig.clip(QStringLiteral("lift"))};
    lift->sampleInto(pose, 0.25);
    QCOMPARE(stackDepth(pose), 2.5F);
    QCOMPARE(pose.curves.value(QStringLiteral("open")), 0.25F);
    // Held past the end.
    lift->sampleInto(pose, 3.0);
    QCOMPARE(stackDepth(pose), 10.0F);
    QCOMPARE(pose.curves.value(QStringLiteral("open")), 1.0F);
    // A bone the clip has no track for keeps its value.
    QCOMPARE(pose.bones.at(2).translation, (QVector3D{30.0F, 30.0F, 0.0F}));
}

void TestFaceRig::morphsByCurve()
{
    const FaceRig rig{loadRig()};
    FacePose pose{rig.referencePose()};
    const auto lowest = [&rig](const FacePose &p) {
        double y{0.0};
        for (const QPointF &corner : rig.draw(p)) {
            y = std::max(y, corner.y());
        }
        return y;
    };
    QCOMPARE(lowest(pose), 40.0);
    pose.curves.insert(QStringLiteral("open"), 0.5F);
    QCOMPARE(lowest(pose), 43.0);
}

void TestFaceRig::composesAndRelatesTransforms()
{
    const BoneTransform parent{QVector3D{1.0F, 2.0F, 3.0F}, QQuaternion::fromAxisAndAngle(0.0F, 0.0F, 1.0F, 90.0F),
                               QVector3D{2.0F, 1.0F, 1.0F}};
    const BoneTransform local{QVector3D{1.0F, 0.0F, 0.0F}, QQuaternion::fromAxisAndAngle(1.0F, 0.0F, 0.0F, 30.0F),
                              QVector3D{1.0F, 3.0F, 1.0F}};
    const BoneTransform world{composed(local, parent)};
    // The parent's scale stretches the child's offset before its rotation
    // turns it: x 2 turned a quarter about z is y 2.
    QVERIFY(qFuzzyCompare(world.translation, (QVector3D{1.0F, 4.0F, 3.0F})));
    QCOMPARE(world.scale, (QVector3D{2.0F, 3.0F, 1.0F}));
    const BoneTransform back{relativeTo(world, parent)};
    QVERIFY(qFuzzyCompare(back.translation, local.translation));
    QVERIFY(qFuzzyCompare(back.scale, local.scale));
    QVERIFY(std::abs(QQuaternion::dotProduct(back.rotation, local.rotation)) > 0.99999F);
}

void TestFaceRig::findsWhereAClipChanges()
{
    const FaceRig rig{loadRig()};
    const FaceClip *step{rig.clip(QStringLiteral("step"))};
    // Keys 2 and 3 differ: the clip changes from 2 s to 3 s and holds
    // otherwise.
    QCOMPARE(step->changes.size(), 1);
    QCOMPARE(step->changes.first().first, 2.0);
    QCOMPARE(step->changes.first().second, 3.0);
    QCOMPARE(step->untilChange(0.5, true), 1.5);
    QCOMPARE(step->untilChange(2.5, true), 0.0);
    QCOMPARE(step->untilChange(3.5, true), 2.5);
    QCOMPARE(step->untilChange(3.5, false), never);
    QCOMPARE(rig.clip(QStringLiteral("hold"))->untilChange(0.0, true), never);
}

void TestFaceRig::blendsInAndOutALoopingMontage()
{
    const FaceRig rig{loadRig()};
    FaceAnimator animator{&rig};
    QVERIFY(animator.play(QStringLiteral("hold"), true));
    QCOMPARE(animator.playing(), QStringLiteral("hold"));
    // Depth follows the montage from its first weight on.
    animator.advance(0.05);
    QCOMPARE(stackDepth(animator.pose()), 10.0F);
    animator.advance(0.1);
    QCOMPARE(stackDepth(animator.pose()), 10.0F);
    animator.advance(10.0);
    QCOMPARE(animator.playing(), QStringLiteral("hold"));
    QVERIFY(animator.takeFinished().isEmpty());

    animator.stop(QStringLiteral("hold"));
    QCOMPARE(animator.playing(), QString{});
    // And keeps to it until the last of its weight is gone.
    animator.advance(0.05);
    QCOMPARE(stackDepth(animator.pose()), 10.0F);
    QVERIFY(animator.takeFinished().isEmpty());
    animator.advance(0.06);
    QCOMPARE(animator.takeFinished(), QStringList{QStringLiteral("hold")});
    QCOMPARE(stackDepth(animator.pose()), 0.0F);
}

void TestFaceRig::endsAMontageOnItsTiming()
{
    const FaceRig rig{loadRig()};
    FaceAnimator animator{&rig};
    QVERIFY(!animator.play(QStringLiteral("purr"), false));
    QVERIFY(animator.play(QStringLiteral("lift"), false));
    for (int frame{0}; frame < 57; ++frame) {
        animator.advance(1.0 / 60.0);
    }
    // Blending out since 0.9 s, so no longer playing, and not ended yet.
    QCOMPARE(animator.playing(), QString{});
    QVERIFY(animator.takeFinished().isEmpty());
    for (int frame{0}; frame < 4; ++frame) {
        animator.advance(1.0 / 60.0);
    }
    QCOMPARE(animator.takeFinished(), QStringList{QStringLiteral("lift")});
    QVERIFY(animator.takeFinished().isEmpty());
}

void TestFaceRig::blendsOthersOutForANewMontage()
{
    const FaceRig rig{loadRig()};
    FaceAnimator animator{&rig};
    QVERIFY(animator.play(QStringLiteral("hold"), true));
    animator.advance(0.2);
    QVERIFY(animator.play(QStringLiteral("lift"), false));
    QCOMPARE(animator.playing(), QStringLiteral("lift"));
    animator.advance(0.05);
    QVERIFY(animator.takeFinished().isEmpty());
    animator.advance(0.06);
    QCOMPARE(animator.takeFinished(), QStringList{QStringLiteral("hold")});
    QCOMPARE(animator.playing(), QStringLiteral("lift"));
}

void TestFaceRig::swapsLayersAtOnceWhileBlending()
{
    const FaceRig rig{winkingRig()};
    FaceAnimator animator{&rig};
    QVERIFY(showsTheEye(rig.draw(animator.pose())));

    QVERIFY(animator.play(QStringLiteral("wink"), true));
    for (int step{0}; step < 120; ++step) {
        animator.advance(0.001);
        const QList<QPointF> corners{rig.draw(animator.pose())};
        QVERIFY2(showsTheEye(corners), qPrintable(QStringLiteral("empty blending in at %1 ms").arg(step + 1)));
        // The lid replaces the front quad at once.
        QCOMPARE(leftEdgeWithin(corners, 0.0, 25.0), -1.0);
    }

    animator.stop(QStringLiteral("wink"));
    for (int step{0}; step < 120; ++step) {
        animator.advance(0.001);
        QVERIFY2(showsTheEye(rig.draw(animator.pose())),
                 qPrintable(QStringLiteral("empty blending out at %1 ms").arg(step + 1)));
    }
    QCOMPARE(animator.takeFinished(), QStringList{QStringLiteral("wink")});
    QCOMPARE(leftEdgeWithin(rig.draw(animator.pose()), 0.0, 25.0), 10.0);
}

void TestFaceRig::finishesBlendingInBeforeAStop()
{
    const FaceRig rig{loadRig()};
    FaceAnimator animator{&rig};
    QVERIFY(animator.play(QStringLiteral("hold"), true));
    animator.advance(0.02);

    animator.stop(QStringLiteral("hold"));
    QCOMPARE(animator.playing(), QStringLiteral("hold"));
    // Full weight at 0.1 s: the blend out starts there and takes 0.1 s.
    animator.advance(0.09);
    QCOMPARE(animator.playing(), QString{});
    animator.advance(0.09);
    QVERIFY(animator.takeFinished().isEmpty());
    QCOMPARE(stackDepth(animator.pose()), 10.0F);
    animator.advance(0.02);
    QCOMPARE(animator.takeFinished(), QStringList{QStringLiteral("hold")});
    QCOMPARE(stackDepth(animator.pose()), 0.0F);
}

void TestFaceRig::stopsAMontageAtFullWeightAtOnce()
{
    const FaceRig rig{loadRig()};
    FaceAnimator animator{&rig};
    QVERIFY(animator.play(QStringLiteral("hold"), true));
    animator.advance(0.15);

    animator.stop(QStringLiteral("hold"));
    QCOMPARE(animator.playing(), QString{});
    animator.advance(0.11);
    QCOMPARE(animator.takeFinished(), QStringList{QStringLiteral("hold")});
}

void TestFaceRig::drawsOnlyTheTrianglesOfTheBonesAsked()
{
    const FaceRig rig{loadRig()};
    const QList<QPointF> mark{rig.draw(rig.referencePose(), {rig.boneIndex(QStringLiteral("mark"))})};
    QCOMPARE(mark.size(), 6);
    QCOMPARE(leftEdgeWithin(mark, 25.0, 50.0), 30.0);
    QCOMPARE(leftEdgeWithin(mark, 0.0, 25.0), -1.0);
    QVERIFY(rig.draw(rig.referencePose(), QList<int>{}).isEmpty());
}

void TestFaceRig::neverEmptiesAnEyeOfTheShippedFace()
{
    QString error;
    const std::optional<FaceRig> loaded{shippedFace(&error)};
    QVERIFY2(loaded.has_value(), qPrintable(error));
    const FaceRig &rig{*loaded};
    const QList<int> left{eyeBones(rig, QLatin1Char('L'))};
    const QList<int> right{eyeBones(rig, QLatin1Char('R'))};
    QCOMPARE(left.size(), 4);
    QCOMPARE(right.size(), 4);
    const QVariantMap inputs{rig.defaultInputs()};
    // The rig's own loop, and the two held poses the face blinks with.
    const QStringList bases{rig.baseAnimation(), QStringLiteral("open"), QStringLiteral("closed")};
    QStringList montages{rig.animationNames()};
    for (const QString &base : bases) {
        QVERIFY2(rig.clip(base) != nullptr, qPrintable(base));
        montages.removeAll(base);
    }

    // Every frame, `step` seconds apart, until `until` seconds have passed or
    // every montage has ended.
    const auto run = [&](FaceAnimator &animator, double until, double step, const QString &what,
                         const std::function<void(double)> &at) {
        for (double time{0.0}; time < until; time += step) {
            at(time);
            animator.advance(step);
            const FacePose pose{rig.evaluate(animator.pose(), inputs, {})};
            if (rig.draw(pose, left).isEmpty() || rig.draw(pose, right).isEmpty()) {
                return QStringLiteral("%1: an eye is empty at %2 s").arg(what).arg(time + step);
            }
        }
        return QString{};
    };

    // Each base alone, through a whole loop.
    for (const QString &base : bases) {
        FaceAnimator animator{&rig};
        animator.setBase(base);
        const QString failure{run(animator, std::max(rig.clip(base)->length, 0.1), 0.001, base,
                                  [](double) {})};
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
    }

    // Each montage over each base, from several points of the rig's loop,
    // stopped at once, part way into its blend, and well after it.
    for (const QString &base : bases) {
        const QList<double> baseTimes{rig.clip(base)->length > 0.0 ? QList<double>{0.0, 0.03, 0.1, 1.0}
                                                                  : QList<double>{0.0}};
        for (const QString &name : std::as_const(montages)) {
            const bool loop{rig.clip(name)->length <= 0.0};
            for (const double baseTime : baseTimes) {
                for (const double stopAt : {0.0, 0.03, 0.4}) {
                    FaceAnimator animator{&rig};
                    animator.setBase(base);
                    animator.advance(baseTime);
                    QVERIFY(animator.play(name, loop));
                    const QString failure{run(animator, rig.clip(name)->length + 0.8, 0.001,
                                              QStringLiteral("%1 over %2 from %3 s, stopped at %4 s").arg(name, base).arg(baseTime).arg(stopAt),
                                              [&](double time) {
                                                  if (loop && time <= stopAt && stopAt < time + 0.001) {
                                                      animator.stop(name);
                                                  }
                                              })};
                    QVERIFY2(failure.isEmpty(), qPrintable(failure));
                }
            }
        }
    }

    // A blink of 100 ms under each montage: before its blend starts, part
    // way into it, and once it plays fully.
    for (const QString &name : std::as_const(montages)) {
        const bool loop{rig.clip(name)->length <= 0.0};
        for (const double blinkAt : {0.0, 0.05, 0.4}) {
            FaceAnimator animator{&rig};
            animator.setBase(QStringLiteral("open"));
            QVERIFY(animator.play(name, loop));
            const QString failure{run(animator, rig.clip(name)->length + 0.8, 0.001,
                                      QStringLiteral("%1 with a blink at %2 s").arg(name).arg(blinkAt),
                                      [&](double time) {
                                          if (time <= blinkAt && blinkAt < time + 0.001) {
                                              animator.setBase(QStringLiteral("closed"));
                                          } else if (time <= blinkAt + 0.1 && blinkAt + 0.1 < time + 0.001) {
                                              animator.setBase(QStringLiteral("open"));
                                          }
                                      })};
            QVERIFY2(failure.isEmpty(), qPrintable(failure));
        }
    }

    // Each montage taken over by every other one, part way into its blend
    // and once it plays fully.
    for (const QString &first : std::as_const(montages)) {
        for (const QString &second : std::as_const(montages)) {
            for (const double switchAt : {0.03, 0.4}) {
                FaceAnimator animator{&rig};
                animator.setBase(rig.baseAnimation());
                QVERIFY(animator.play(first, rig.clip(first)->length <= 0.0));
                const bool secondLoops{rig.clip(second)->length <= 0.0};
                const QString failure{run(animator, switchAt + rig.clip(second)->length + 0.5, 0.002,
                                          QStringLiteral("%1 taken over by %2 at %3 s").arg(first, second).arg(switchAt),
                                          [&](double time) {
                                              if (time <= switchAt && switchAt < time + 0.002) {
                                                  animator.play(second, secondLoops);
                                              }
                                          })};
                QVERIFY2(failure.isEmpty(), qPrintable(failure));
            }
        }
    }
}

void TestFaceRig::sleepsUntilTheBaseMovesAgain()
{
    const FaceRig rig{loadRig()};
    FaceAnimator animator{&rig};
    QCOMPARE(animator.untilChange(), never);

    animator.setBase(QStringLiteral("step"));
    QCOMPARE(animator.untilChange(), 2.0);
    animator.advance(2.5);
    QCOMPARE(animator.untilChange(), 0.0);
    animator.advance(1.0);
    QCOMPARE(animator.untilChange(), 2.5);

    // A montage blending in is a change; once it covers the base, only the
    // montage decides.
    QVERIFY(animator.play(QStringLiteral("hold"), true));
    QCOMPARE(animator.untilChange(), 0.0);
    animator.advance(0.2);
    QCOMPARE(animator.untilChange(), never);
}

void TestFaceRig::appliesTheBlendedBranchByItsInput()
{
    const FaceRig rig{loadRig()};
    QVariantMap inputs{rig.defaultInputs()};
    inputs.insert(QStringLiteral("eye"), QVariant::fromValue(QVector3D{4.0F, 0.0F, 0.0F}));
    const auto markLeft = [&rig](const FacePose &pose) { return leftEdgeWithin(rig.draw(pose), 25.0, 50.0); };

    QCOMPARE(markLeft(rig.evaluate(rig.referencePose(), inputs, {})), 30.0);
    inputs.insert(QStringLiteral("angry"), 1.0);
    QCOMPARE(markLeft(rig.evaluate(rig.referencePose(), inputs, {})), 34.0);
    inputs.insert(QStringLiteral("angry"), 0.5);
    QCOMPARE(markLeft(rig.evaluate(rig.referencePose(), inputs, {})), 32.0);
}

void TestFaceRig::offsetsABoneOnTop()
{
    const FaceRig rig{loadRig()};
    const QHash<int, QVector3D> offsets{{rig.boneIndex(QStringLiteral("stack")), QVector3D{0.0F, 0.0F, 10.0F}}};
    const QList<QPointF> corners{rig.draw(rig.evaluate(rig.referencePose(), rig.defaultInputs(), offsets))};
    QCOMPARE(leftEdgeWithin(corners, 0.0, 25.0), -1.0);
    QCOMPARE(leftEdgeWithin(corners, 50.0, 80.0), 60.0);
}

void TestFaceRig::addsAnimationsOnlyWhenAllAreConsistent()
{
    FaceRig rig{loadRig()};
    const QJsonObject bad{QJsonDocument::fromJson(R"({"animations": {
        "hold": {"length": 0, "frames": 1, "tracks": {"stack": {"translation": [[0, 0, 3]]}}, "curves": {}},
        "wag": {"length": 1, "frames": 2, "tracks": {"tail": {}}, "curves": {}}
    }})").object()};
    QString error;
    QVERIFY(!rig.addAnimations(bad, &error));
    QVERIFY(error.contains(QStringLiteral("wag")));
    QCOMPARE(rig.clip(QStringLiteral("wag")), nullptr);
    FacePose pose{rig.referencePose()};
    rig.clip(QStringLiteral("hold"))->sampleInto(pose, 0.0);
    QCOMPARE(stackDepth(pose), 10.0F);

    const QJsonObject good{QJsonDocument::fromJson(R"({"animations": {
        "hold": {"length": 0, "frames": 1, "tracks": {"stack": {"translation": [[0, 0, 3]]}}, "curves": {}}
    }})").object()};
    QVERIFY2(rig.addAnimations(good, &error), qPrintable(error));
    rig.clip(QStringLiteral("hold"))->sampleInto(pose, 0.0);
    QCOMPARE(stackDepth(pose), 3.0F);
}

QTEST_GUILESS_MAIN(TestFaceRig)
#include "tst_facerig.moc"
