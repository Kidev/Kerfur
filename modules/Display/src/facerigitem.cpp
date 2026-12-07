// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "facerigitem.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QQmlFile>
#include <QSGFlatColorMaterial>
#include <QSGGeometry>
#include <QSGGeometryNode>

#include <cmath>
#include <limits>

namespace Kerfur {

namespace {

// Reads `url` as one JSON object, or says why it could not.
QJsonObject readObject(const QUrl &url, QString *error)
{
    QFile file{QQmlFile::urlToLocalFileOrQrc(url)};
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1: %2").arg(url.toString(), file.errorString());
        return {};
    }
    QJsonParseError parse{};
    const QJsonDocument document{QJsonDocument::fromJson(file.readAll(), &parse)};
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        *error = QStringLiteral("%1: %2").arg(url.toString(),
                                              parse.error != QJsonParseError::NoError
                                                  ? parse.errorString()
                                                  : QStringLiteral("not a JSON object"));
        return {};
    }
    return document.object();
}

} // namespace

FaceRigItem::Ticker::Ticker(FaceRigItem *item)
    : m_item{item}
{
}

void FaceRigItem::Ticker::updateCurrentTime(int)
{
    m_item->advance();
}

FaceRigItem::FaceRigItem(QQuickItem *parent)
    : QQuickItem{parent}
    , m_ticker{this}
{
    setFlag(ItemHasContents, true);
    m_wake.setSingleShot(true);
    m_wake.setTimerType(Qt::PreciseTimer);
    connect(&m_wake, &QTimer::timeout, this, &FaceRigItem::advance);
    m_clock.start();
}

FaceRigItem::~FaceRigItem()
{
    m_ticker.stop();
}

void FaceRigItem::setSource(const QUrl &source)
{
    if (m_source == source) {
        return;
    }
    m_source = source;
    emit sourceChanged();
    if (isComponentComplete()) {
        load();
    }
}

void FaceRigItem::setAnimationFiles(const QList<QUrl> &files)
{
    if (m_animationFiles == files) {
        return;
    }
    m_animationFiles = files;
    emit animationFilesChanged();
    if (isComponentComplete()) {
        load();
    }
}

void FaceRigItem::setBaseAnimation(const QString &name)
{
    m_requestedBase = name;
    m_baseRequested = true;
    if (m_animator.base() == name) {
        return;
    }
    advance();
    m_animator.setBase(name);
    emit baseAnimationChanged();
    refresh();
    schedule();
}

void FaceRigItem::setColor(const QColor &color)
{
    if (m_color == color) {
        return;
    }
    m_color = color;
    emit colorChanged();
    update();
}

QStringList FaceRigItem::animations() const
{
    return m_rig ? m_rig->animationNames() : QStringList{};
}

QSize FaceRigItem::pictureSize() const
{
    return m_rig ? m_rig->pictureSize() : QSize{};
}

QVector3D FaceRigItem::pictureOffset(qreal dx, qreal dy) const
{
    return m_rig ? m_rig->pictureOffset(QPointF{dx, dy}) : QVector3D{};
}

QVariantList FaceRigItem::pupilOffsets(const QStringList &bones, const QPointF &leftAim, const QPointF &rightAim)
{
    if (!m_rig || bones.isEmpty()) {
        return {QPoint{}, QPoint{}};
    }
    auto reach{m_reaches.constFind(bones)};
    if (reach == m_reaches.constEnd()) {
        // Measured on the open eyes the base animation starts with, with the
        // graph's inputs as the rig gives them.
        FaceAnimator rest{&*m_rig};
        rest.setBase(m_animator.base());
        std::optional<PupilReach> shared;
        for (const QString &bone : bones) {
            const PupilReach own{PupilReach::measure(*m_rig, rest.pose(), m_rig->defaultInputs(), m_rig->boneIndex(bone))};
            if (own.count() <= 1) {
                qWarning("FaceRig: %s moves no pupil that can move", qPrintable(bone));
            }
            shared = shared ? shared->intersected(own) : own;
        }
        reach = m_reaches.insert(bones, *shared);
    }
    const auto toward{[&reach](const QPointF &aim) { return reach->toward(aim, std::hypot(aim.x(), aim.y())); }};
    const PupilHold::Offsets held{m_pupilHold.place(leftAim, rightAim, {toward(leftAim), toward(rightAim)})};
    return {held.left, held.right};
}

bool FaceRigItem::play(const QString &name, bool loop)
{
    advance();
    if (!m_animator.play(name, loop)) {
        qWarning("FaceRig: no animation called %s", qPrintable(name));
        return false;
    }
    advance();
    return true;
}

void FaceRigItem::stop(const QString &name)
{
    advance();
    m_animator.stop(name);
    advance();
}

qreal FaceRigItem::duration(const QString &name) const
{
    const FaceClip *clip{m_rig ? m_rig->clip(name) : nullptr};
    return clip == nullptr ? -1.0 : clip->length;
}

bool FaceRigItem::setInput(const QString &name, const QVariant &value)
{
    const auto current{m_inputs.constFind(name)};
    if (current == m_inputs.constEnd()) {
        qWarning("FaceRig: no input called %s", qPrintable(name));
        return false;
    }
    QVariant accepted;
    if (current->typeId() == QMetaType::QVector3D) {
        if (value.typeId() == QMetaType::QVector3D) {
            accepted = value;
        } else if (const QVariantList list{value.toList()}; list.size() == 3) {
            accepted = QVariant::fromValue(QVector3D{list.at(0).toFloat(), list.at(1).toFloat(), list.at(2).toFloat()});
        }
    } else {
        bool ok{false};
        const double number{value.toDouble(&ok)};
        if (ok && std::isfinite(number)) {
            accepted = number;
        }
    }
    if (!accepted.isValid()) {
        qWarning("FaceRig: input %s takes a %s", qPrintable(name),
                 current->typeId() == QMetaType::QVector3D ? "vector3d" : "number");
        return false;
    }
    m_inputs.insert(name, accepted);
    refresh();
    return true;
}

bool FaceRigItem::setBoneOffset(const QString &bone, const QVector3D &offset)
{
    const int index{m_rig ? m_rig->boneIndex(bone) : -1};
    if (index < 0) {
        qWarning("FaceRig: no bone called %s", qPrintable(bone));
        return false;
    }
    if (m_offsets.value(index) == offset) {
        return true;
    }
    if (offset.isNull()) {
        m_offsets.remove(index);
    } else {
        m_offsets.insert(index, offset);
    }
    refresh();
    return true;
}

void FaceRigItem::componentComplete()
{
    QQuickItem::componentComplete();
    load();
}

void FaceRigItem::load()
{
    m_ticker.stop();
    m_wake.stop();
    m_rig.reset();
    m_animator.setRig(nullptr);
    m_inputs.clear();
    m_offsets.clear();
    m_reaches.clear();
    m_pupilHold.reset();

    QString error;
    if (!m_source.isEmpty()) {
        const QJsonObject json{readObject(m_source, &error)};
        if (error.isEmpty()) {
            m_rig = FaceRig::fromJson(json, &error);
        }
        for (const QUrl &file : m_animationFiles) {
            if (!m_rig) {
                break;
            }
            const QJsonObject extra{readObject(file, &error)};
            if (error.isEmpty() && !m_rig->addAnimations(extra, &error)) {
                error = QStringLiteral("%1: %2").arg(file.toString(), error);
            }
            if (!error.isEmpty()) {
                m_rig.reset();
            }
        }
    }
    if (!error.isEmpty()) {
        qWarning("FaceRig: %s", qPrintable(error));
    }
    setErrorString(error);

    const QString previousBase{m_animator.base()};
    if (m_rig) {
        m_animator.setRig(&*m_rig);
        m_inputs = m_rig->defaultInputs();
        m_animator.setBase(m_baseRequested ? m_requestedBase : m_rig->baseAnimation());
        setImplicitSize(m_rig->pictureSize().width(), m_rig->pictureSize().height());
    } else {
        m_animator.setBase(m_baseRequested ? m_requestedBase : QString{});
    }
    if (m_animator.base() != previousBase) {
        emit baseAnimationChanged();
    }
    emit loaded();
    m_clock.restart();
    advance();
}

void FaceRigItem::setErrorString(const QString &error)
{
    if (m_errorString == error) {
        return;
    }
    m_errorString = error;
    emit errorStringChanged();
}

void FaceRigItem::advance()
{
    const double seconds{static_cast<double>(m_clock.nsecsElapsed()) / 1e9};
    m_clock.restart();
    m_animator.advance(seconds);

    const QString playing{m_animator.playing()};
    if (playing != m_playing) {
        m_playing = playing;
        emit playingChanged();
    }
    refresh();
    schedule();
    for (const QString &name : m_animator.takeFinished()) {
        emit finished(name);
    }
}

void FaceRigItem::schedule()
{
    const double wait{m_rig ? m_animator.untilChange() : std::numeric_limits<double>::infinity()};
    if (wait <= 0.0) {
        m_wake.stop();
        if (m_ticker.state() != QAbstractAnimation::Running) {
            m_ticker.start();
        }
        return;
    }
    m_ticker.stop();
    if (std::isinf(wait)) {
        m_wake.stop();
        return;
    }
    // Waking a little late costs at most the first millisecond of a change.
    const double milliseconds{std::ceil(wait * 1000.0)};
    m_wake.start(static_cast<int>(std::min(milliseconds, static_cast<double>(std::numeric_limits<int>::max()))));
}

void FaceRigItem::refresh()
{
    QList<QPointF> corners;
    if (m_rig) {
        corners = m_rig->draw(m_rig->evaluate(m_animator.pose(), m_inputs, m_offsets));
    }
    if (corners != m_corners) {
        m_corners = corners;
        m_cornersChanged = true;
        update();
    }
}

void FaceRigItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        m_cornersChanged = true;
        update();
    }
}

QSGNode *FaceRigItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    auto *node{static_cast<QSGGeometryNode *>(oldNode)};
    if (node == nullptr) {
        node = new QSGGeometryNode;
        auto *geometry{new QSGGeometry{QSGGeometry::defaultAttributes_Point2D(), 0}};
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        node->setMaterial(new QSGFlatColorMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
        m_cornersChanged = true;
    }

    auto *material{static_cast<QSGFlatColorMaterial *>(node->material())};
    if (material->color() != m_color) {
        material->setColor(m_color);
        node->markDirty(QSGNode::DirtyMaterial);
    }

    if (m_cornersChanged) {
        m_cornersChanged = false;
        const QSize picture{pictureSize()};
        const double across{picture.width() > 0 ? width() / picture.width() : 0.0};
        const double down{picture.height() > 0 ? height() / picture.height() : 0.0};
        QSGGeometry *geometry{node->geometry()};
        geometry->allocate(static_cast<int>(m_corners.size()));
        QSGGeometry::Point2D *points{geometry->vertexDataAsPoint2D()};
        for (qsizetype i{0}; i < m_corners.size(); ++i) {
            points[i].set(static_cast<float>(m_corners.at(i).x() * across),
                          static_cast<float>(m_corners.at(i).y() * down));
        }
        node->markDirty(QSGNode::DirtyGeometry);
    }
    return node;
}

} // namespace Kerfur
