// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_FACERIGITEM_H
#define KERFUR_FACERIGITEM_H

#include "faceanimator.h"
#include "facerig.h"
#include "pupilreach.h"

#include <QAbstractAnimation>
#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPointF>
#include <QQmlEngine>
#include <QQuickItem>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector3D>

#include <optional>

namespace Kerfur {

/// The face, drawn from its rig and animated at the timing of each animation.
///
/// `source` is the rig file (`assets/face/rig.json`), `animationFiles` are
/// files with further animations in the same form, merged over the rig's own
/// by name. The face fills the item: the picture's `pictureSize` pixels are
/// stretched to the item's size, so a parent that wants square pixels keeps
/// the picture's aspect.
///
/// `baseAnimation` loops underneath, `play` starts an animation on top and
/// `finished` says when it has ended. Between changes the item does no work:
/// it sleeps until the next moment an animation moves the face, and it
/// redraws only when the drawn shapes differ.
class FaceRigItem : public QQuickItem
{
    Q_OBJECT
    QML_NAMED_ELEMENT(FaceRig)

    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY sourceChanged)
    /// Files of further animations, each an object whose "animations" member
    /// is laid out like the rig's.
    Q_PROPERTY(QList<QUrl> animationFiles READ animationFiles WRITE setAnimationFiles NOTIFY animationFilesChanged)
    /// The animation that loops underneath. Empty until a rig is loaded, then
    /// the one the rig's graph loops, until set.
    Q_PROPERTY(QString baseAnimation READ baseAnimation WRITE setBaseAnimation NOTIFY baseAnimationChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    /// Every animation the rig and `animationFiles` hold, by name.
    Q_PROPERTY(QStringList animations READ animations NOTIFY loaded)
    /// The animation on top that is playing and not yet blending out, or an
    /// empty string.
    Q_PROPERTY(QString playing READ playing NOTIFY playingChanged)
    /// Pixels across and down the picture of the face.
    Q_PROPERTY(QSize pictureSize READ pictureSize NOTIFY loaded)
    /// Why the rig could not be loaded, or an empty string.
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)

public:
    explicit FaceRigItem(QQuickItem *parent = nullptr);
    ~FaceRigItem() override;

    QUrl source() const { return m_source; }
    void setSource(const QUrl &source);
    QList<QUrl> animationFiles() const { return m_animationFiles; }
    void setAnimationFiles(const QList<QUrl> &files);
    QString baseAnimation() const { return m_animator.base(); }
    void setBaseAnimation(const QString &name);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);
    QStringList animations() const;
    QString playing() const { return m_playing; }
    QSize pictureSize() const;
    QString errorString() const { return m_errorString; }

    /// Starts `name` on top of the base, at its own timing. A looping one
    /// plays until `stop`. Returns false for an animation the rig lacks.
    Q_INVOKABLE bool play(const QString &name, bool loop = false);
    /// Blends `name` out.
    Q_INVOKABLE void stop(const QString &name);
    /// Seconds `name` lasts, or -1 for an animation the rig lacks.
    Q_INVOKABLE qreal duration(const QString &name) const;
    /// Sets an input of the rig's graph: a number, or a vector3d. Returns
    /// false, changing nothing, for an input the graph lacks or a value of
    /// the wrong kind.
    Q_INVOKABLE bool setInput(const QString &name, const QVariant &value);
    Q_INVOKABLE QVariant input(const QString &name) const { return m_inputs.value(name); }
    /// Moves `bone` by `offset`, in the rig's component space, on top of
    /// every animation. A null offset removes it. Returns false for a bone
    /// the rig lacks.
    Q_INVOKABLE bool setBoneOffset(const QString &bone, const QVector3D &offset);
    /// A move of `dx` pixels across and `dy` down the picture, as an offset
    /// for `setBoneOffset`.
    Q_INVOKABLE QVector3D pictureOffset(qreal dx, qreal dy) const;
    /// The whole-pixel offsets of the two pupils of the picture, left then
    /// right, that each of `bones`, the bones that move the pupils, can take.
    /// Each aim points the way across and down the picture, and its length,
    /// up to 1, is how far to go towards the farthest offset that way that
    /// keeps every one of those pupils closed (see `PupilReach`). The pupils
    /// stay where they are while their aims waver (see `PupilHold`). The
    /// centre when one of `bones` is missing from the rig or moves no pupil.
    Q_INVOKABLE QVariantList pupilOffsets(const QStringList &bones, const QPointF &leftAim, const QPointF &rightAim);

signals:
    void sourceChanged();
    void animationFilesChanged();
    void baseAnimationChanged();
    void colorChanged();
    void playingChanged();
    void errorStringChanged();
    /// A rig was loaded, or failed to load.
    void loaded();
    /// The animation `name`, started by `play`, has ended or blended out.
    void finished(const QString &name);

protected:
    void componentComplete() override;
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *data) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    /// Calls `advance` once per frame the window draws.
    class Ticker : public QAbstractAnimation
    {
    public:
        explicit Ticker(FaceRigItem *item);
        int duration() const override { return -1; }

    protected:
        void updateCurrentTime(int) override;

    private:
        FaceRigItem *m_item{nullptr};
    };

    void load();
    void setErrorString(const QString &error);
    /// Brings the animations up to now, redraws if the shapes changed, and
    /// decides when to look again.
    void advance();
    void schedule();
    void refresh();

    QUrl m_source;
    QList<QUrl> m_animationFiles;
    QColor m_color{Qt::white};
    QString m_errorString;
    QString m_playing;
    QString m_requestedBase;
    bool m_baseRequested{false};

    std::optional<FaceRig> m_rig;
    FaceAnimator m_animator;
    QVariantMap m_inputs;
    QHash<int, QVector3D> m_offsets;
    /// The reach each set of pupil bones asked about shares, measured on
    /// first use.
    QHash<QStringList, PupilReach> m_reaches;
    PupilHold m_pupilHold;

    /// The drawn triangles, three corners each, in pixels of the picture.
    QList<QPointF> m_corners;
    bool m_cornersChanged{false};

    QElapsedTimer m_clock;
    Ticker m_ticker;
    QTimer m_wake;
};

} // namespace Kerfur

#endif // KERFUR_FACERIGITEM_H
