// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "facerig.h"
#include "pupilreach.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTest>

#include <cmath>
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

    void holdTakesTheFirstOffsets();
    void holdKeepsCrossedPupilsWhileTheAimWavers();
    void holdMovesBothPupilsOnceTheAimMoves();
    void holdGivesEqualAimsEqualOffsets();
    void holdForgetsOnReset();
    void heldPupilsStopHoppingOnTheReach();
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

void TestPupilReach::holdTakesTheFirstOffsets()
{
    PupilHold hold;
    const PupilHold::Offsets wanted{QPoint{2, 0}, QPoint{-1, 1}};
    QCOMPARE(hold.place(QPointF{0.4, 0.0}, QPointF{-0.2, 0.2}, wanted), wanted);
}

/// Crossed eyes aim apart, so a wobble of the aim crosses a pixel line for
/// one pupil and not the other: that pupil stays where it is.
void TestPupilReach::holdKeepsCrossedPupilsWhileTheAimWavers()
{
    PupilHold hold;
    const PupilHold::Offsets first{QPoint{2, 0}, QPoint{1, 0}};
    QCOMPARE(hold.place(QPointF{0.41, 0.0}, QPointF{0.21, 0.0}, first), first);
    const PupilHold::Offsets hopped{QPoint{1, 0}, QPoint{1, 0}};
    for (int wobble{0}; wobble < 10; ++wobble) {
        const double step{wobble % 2 == 0 ? -0.03 : 0.02};
        const PupilHold::Offsets wanted{wobble % 2 == 0 ? hopped : first};
        QCOMPARE(hold.place(QPointF{0.41 + step, 0.0}, QPointF{0.21 + step, 0.0}, wanted), first);
    }
}

void TestPupilReach::holdMovesBothPupilsOnceTheAimMoves()
{
    PupilHold hold;
    const PupilHold::Offsets first{QPoint{2, 0}, QPoint{1, 0}};
    hold.place(QPointF{0.41, 0.0}, QPointF{0.21, 0.0}, first);

    // Within the margin of where they last moved, on either eye.
    const PupilHold::Offsets wanted{QPoint{1, 0}, QPoint{0, 0}};
    const double near{PupilHold::defaultMargin * 0.9};
    QCOMPARE(hold.place(QPointF{0.41 - near, 0.0}, QPointF{0.21 - near, 0.0}, wanted), first);
    QCOMPARE(hold.place(QPointF{0.41, near}, QPointF{0.21, 0.0}, wanted), first);

    // Past it, on one eye only: both take what they are given.
    const double far{PupilHold::defaultMargin * 1.1};
    QCOMPARE(hold.place(QPointF{0.41, 0.0}, QPointF{0.21 - far, 0.0}, wanted), wanted);
    // And they are held where they moved to.
    QCOMPARE(hold.place(QPointF{0.41 + near, 0.0}, QPointF{0.21 - far + near, 0.0}, first), wanted);
}

/// Eyes that stop crossing look the same way: an offset left over from the
/// crossing would leave them a pixel apart.
void TestPupilReach::holdGivesEqualAimsEqualOffsets()
{
    PupilHold hold;
    const PupilHold::Offsets crossed{QPoint{2, 0}, QPoint{1, 0}};
    hold.place(QPointF{0.43, 0.0}, QPointF{0.37, 0.0}, crossed);

    const PupilHold::Offsets straight{QPoint{2, 0}, QPoint{2, 0}};
    QCOMPARE(hold.place(QPointF{0.4, 0.0}, QPointF{0.4, 0.0}, straight), straight);

    // Equal offsets are held like any others.
    QCOMPARE(hold.place(QPointF{0.38, 0.0}, QPointF{0.38, 0.0}, PupilHold::Offsets{QPoint{1, 0}, QPoint{1, 0}}),
             straight);
}

void TestPupilReach::holdForgetsOnReset()
{
    PupilHold hold;
    const PupilHold::Offsets first{QPoint{2, 0}, QPoint{1, 0}};
    hold.place(QPointF{0.41, 0.0}, QPointF{0.21, 0.0}, first);
    hold.reset();
    const PupilHold::Offsets wanted{QPoint{1, 0}, QPoint{1, 0}};
    QCOMPARE(hold.place(QPointF{0.4, 0.0}, QPointF{0.2, 0.0}, wanted), wanted);
}

/// On a real reach, an aim sitting on a pixel line moves a lone pupil back
/// and forth, and the held one stays put.
void TestPupilReach::heldPupilsStopHoppingOnTheReach()
{
    const PupilReach reach{reachOf(QStringLiteral("pupil"))};
    const auto toward{[&reach](const QPointF &aim) { return reach.toward(aim, std::hypot(aim.x(), aim.y())); }};

    // A pixel line along the x axis for the left pupil, and an aim well
    // inside a pixel for the right one.
    double line{-1.0};
    for (double x{0.01}; x < 1.0 && line < 0.0; x += 0.001) {
        if (toward(QPointF{x, 0.0}) != toward(QPointF{x - 0.001, 0.0})) {
            line = x;
        }
    }
    QVERIFY(line > 0.0);
    const QPointF right{-0.5, 0.0};
    QVERIFY(toward(right - QPointF{0.02, 0.0}) == toward(right + QPointF{0.02, 0.0}));

    PupilHold hold;
    QSet<QPoint> lonePositions;
    QSet<QPoint> heldPositions;
    for (int wobble{0}; wobble < 20; ++wobble) {
        const double step{wobble % 2 == 0 ? 0.01 : -0.01};
        const QPointF left{line + step, 0.0};
        const QPointF shiftedRight{right.x() + step, 0.0};
        const PupilHold::Offsets wanted{toward(left), toward(shiftedRight)};
        const PupilHold::Offsets held{hold.place(left, shiftedRight, wanted)};
        lonePositions.insert(wanted.left);
        heldPositions.insert(held.left);
        QCOMPARE(held.right, toward(right));
    }
    QCOMPARE(lonePositions.size(), 2);
    QCOMPARE(heldPositions.size(), 1);
}

QTEST_GUILESS_MAIN(TestPupilReach)
#include "tst_pupilreach.moc"
