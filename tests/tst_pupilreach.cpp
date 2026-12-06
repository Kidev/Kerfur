// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "facerig.h"
#include "pupilreach.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <optional>

using namespace Kerfur;

namespace {

// A square rim 20 pixels across on `rim`, around a square hole 10 across on
// `pupil`, which leaves five pixels of rim on every side. `root` sits at the
// corner of the picture, outside the hole. One unit is one pixel.
const QByteArray rigJson{R"({
    "picture": {"width": 40, "height": 40, "left": 0, "right": 40, "top": 0, "bottom": 40},
    "layers": {"near": 0.1, "far": -9.9},
    "bones": [
        {"name": "root", "parent": -1, "translation": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
        {"name": "rim", "parent": 0, "translation": [20, 20, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
        {"name": "pupil", "parent": 0, "translation": [20, 20, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]}
    ],
    "mesh": {
        "positions": [
            [10, 10, 0], [30, 10, 0], [30, 30, 0], [10, 30, 0],
            [15, 15, 0], [25, 15, 0], [25, 25, 0], [15, 25, 0]
        ],
        "influences": [
            [[1, 1]], [[1, 1]], [[1, 1]], [[1, 1]],
            [[2, 1]], [[2, 1]], [[2, 1]], [[2, 1]]
        ],
        "triangles": [0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7]
    },
    "graph": {"base": ""},
    "montage": {"blendIn": 0, "blendOut": 0}
})"};

constexpr int limit{8};

FaceRig loadRig()
{
    QString error;
    std::optional<FaceRig> rig{FaceRig::fromJson(QJsonDocument::fromJson(rigJson).object(), &error)};
    if (!rig) {
        qFatal("the test rig does not load: %s", qPrintable(error));
    }
    return *rig;
}

PupilReach reachOf(const QString &bone, int within = limit)
{
    const FaceRig rig{loadRig()};
    return PupilReach::measure(rig, rig.referencePose(), rig.defaultInputs(), rig.boneIndex(bone), within);
}

// The two triangles of the rectangle from (left, top) to (right, bottom).
QList<QPointF> rectangle(qreal left, qreal top, qreal right, qreal bottom)
{
    return {QPointF{left, top}, QPointF{right, top}, QPointF{right, bottom},
            QPointF{left, top}, QPointF{right, bottom}, QPointF{left, bottom}};
}

} // namespace

class TestPupilReach : public QObject
{
    Q_OBJECT

private slots:
    void lightsAPixelFromThreeSamples();
    void leavesAPixelOfTwoSamplesDark();
    void findsAClosedHole();
    void refusesARegionThatReachesTheEdge();
    void reachesWhileOnePixelOfRimRemains();
    void refusesAMoveThatOpensTheRim();
    void walksTowardsADirection();
    void holdsTheCentreForABoneOutsideAHole();
    void sharesOnlyWhatBothReach();
};

void TestPupilReach::lightsAPixelFromThreeSamples()
{
    // The left column of a pixel's four by four samples.
    const QBitArray lit{litPixels(rectangle(0.0, 0.0, 0.25, 1.0), QSize{2, 1})};
    QVERIFY(lit.testBit(0));
    QVERIFY(!lit.testBit(1));
}

void TestPupilReach::leavesAPixelOfTwoSamplesDark()
{
    const QBitArray lit{litPixels(rectangle(0.0, 0.0, 0.25, 0.5), QSize{2, 1})};
    QVERIFY(!lit.testBit(0));
}

void TestPupilReach::findsAClosedHole()
{
    const FaceRig rig{loadRig()};
    const QBitArray lit{litPixels(rig.draw(rig.referencePose()), rig.pictureSize())};
    const QList<QPoint> hole{enclosedRegion(lit, rig.pictureSize(), QPoint{20, 20})};
    QCOMPARE(hole.size(), 100);
    QCOMPARE(hole.first(), QPoint(15, 15));
    QCOMPARE(hole.last(), QPoint(24, 24));
}

void TestPupilReach::refusesARegionThatReachesTheEdge()
{
    const FaceRig rig{loadRig()};
    const QBitArray lit{litPixels(rig.draw(rig.referencePose()), rig.pictureSize())};
    QVERIFY(enclosedRegion(lit, rig.pictureSize(), QPoint{5, 5}).isEmpty());
    // A lit seed has no region at all.
    QVERIFY(enclosedRegion(lit, rig.pictureSize(), QPoint{12, 20}).isEmpty());
}

void TestPupilReach::reachesWhileOnePixelOfRimRemains()
{
    const PupilReach reach{reachOf(QStringLiteral("pupil"))};
    QCOMPARE(reach.count(), 81);
    QVERIFY(reach.reaches(QPoint{4, 0}));
    QVERIFY(reach.reaches(QPoint{-4, 0}));
    QVERIFY(reach.reaches(QPoint{0, 4}));
    QVERIFY(reach.reaches(QPoint{4, 4}));
    QVERIFY(reach.reaches(QPoint{-4, -4}));
}

void TestPupilReach::refusesAMoveThatOpensTheRim()
{
    const PupilReach reach{reachOf(QStringLiteral("pupil"))};
    QVERIFY(!reach.reaches(QPoint{5, 0}));
    QVERIFY(!reach.reaches(QPoint{0, -5}));
    QVERIFY(!reach.reaches(QPoint{5, 5}));
    QVERIFY(!reach.reaches(QPoint{limit + 1, 0}));
}

void TestPupilReach::walksTowardsADirection()
{
    const PupilReach reach{reachOf(QStringLiteral("pupil"))};
    QCOMPARE(reach.toward(QPointF{1.0, 0.0}, 1.0), QPoint(4, 0));
    QCOMPARE(reach.toward(QPointF{3.0, 3.0}, 1.0), QPoint(4, 4));
    QCOMPARE(reach.toward(QPointF{1.0, 0.0}, 0.5), QPoint(2, 0));
    QCOMPARE(reach.toward(QPointF{-1.0, 0.0}, 2.0), QPoint(-4, 0));
    QCOMPARE(reach.toward(QPointF{0.0, 0.0}, 1.0), QPoint(0, 0));
    QCOMPARE(reach.toward(QPointF{0.0, 1.0}, 0.0), QPoint(0, 0));
}

void TestPupilReach::holdsTheCentreForABoneOutsideAHole()
{
    const PupilReach reach{reachOf(QStringLiteral("root"))};
    QCOMPARE(reach.count(), 1);
    QVERIFY(reach.reaches(QPoint{0, 0}));
    QCOMPARE(reach.toward(QPointF{1.0, 0.0}, 1.0), QPoint(0, 0));
    QCOMPARE(PupilReach{}.toward(QPointF{0.0, 1.0}, 1.0), QPoint(0, 0));
}

void TestPupilReach::sharesOnlyWhatBothReach()
{
    const PupilReach full{reachOf(QStringLiteral("pupil"))};
    const PupilReach near{reachOf(QStringLiteral("pupil"), 2)};
    const PupilReach shared{full.intersected(near)};
    QCOMPARE(shared.count(), 25);
    QVERIFY(shared.reaches(QPoint{2, -2}));
    QVERIFY(!shared.reaches(QPoint{3, 0}));
    QCOMPARE(shared.toward(QPointF{1.0, 0.0}, 1.0), QPoint(2, 0));
    QCOMPARE(full.intersected(full).count(), 81);
    QCOMPARE(full.intersected(reachOf(QStringLiteral("root"))).count(), 1);
}

QTEST_GUILESS_MAIN(TestPupilReach)
#include "tst_pupilreach.moc"
