// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "faceanimator.h"
#include "facerig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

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
    animator.advance(0.05);
    QVERIFY(qFuzzyCompare(stackDepth(animator.pose()), 5.0F));
    animator.advance(0.1);
    QCOMPARE(stackDepth(animator.pose()), 10.0F);
    animator.advance(10.0);
    QCOMPARE(animator.playing(), QStringLiteral("hold"));
    QVERIFY(animator.takeFinished().isEmpty());

    animator.stop(QStringLiteral("hold"));
    QCOMPARE(animator.playing(), QString{});
    animator.advance(0.05);
    QVERIFY(qFuzzyCompare(stackDepth(animator.pose()), 5.0F));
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
