// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "faceanimator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Kerfur {

namespace {

constexpr double never{std::numeric_limits<double>::infinity()};

} // namespace

FaceAnimator::FaceAnimator(const FaceRig *rig)
    : m_rig{rig}
{
}

void FaceAnimator::setRig(const FaceRig *rig)
{
    m_rig = rig;
    m_montages.clear();
    m_finished.clear();
    m_baseTime = 0.0;
}

void FaceAnimator::setBase(const QString &name)
{
    m_base = name;
}

double FaceAnimator::blendInRate() const
{
    const double time{m_rig == nullptr ? 0.0 : m_rig->montageBlendIn()};
    return time > 0.0 ? 1.0 / time : never;
}

void FaceAnimator::blendOut(Montage &montage, double seconds) const
{
    if (montage.fall > 0.0) {
        return;
    }
    // The whole blend takes `seconds` from full weight, so a partial weight
    // takes its share of it.
    montage.fall = seconds > 0.0 ? 1.0 / seconds : never;
}

bool FaceAnimator::play(const QString &name, bool loop)
{
    const FaceClip *clip{m_rig == nullptr ? nullptr : m_rig->clip(name)};
    if (clip == nullptr) {
        return false;
    }
    for (Montage &montage : m_montages) {
        blendOut(montage, m_rig->montageBlendIn());
    }
    m_montages.append(Montage{name, clip, 0.0, std::isinf(blendInRate()) ? 1.0 : 0.0, loop, 0.0, false});
    return true;
}

void FaceAnimator::stop(const QString &name)
{
    for (Montage &montage : m_montages) {
        if (montage.name != name || montage.fall > 0.0) {
            continue;
        }
        if (montage.weight < 1.0) {
            montage.stopWhenIn = true;
        } else {
            blendOut(montage, m_rig == nullptr ? 0.0 : m_rig->montageBlendOut());
        }
    }
}

void FaceAnimator::advance(double seconds)
{
    if (m_rig == nullptr || seconds <= 0.0) {
        return;
    }
    if (const FaceClip *base{m_rig->clip(m_base)}) {
        m_baseTime += seconds * m_rig->baseRate();
        if (base->length > 0.0) {
            m_baseTime = std::fmod(m_baseTime, base->length);
        }
    }
    const double blendOutTime{m_rig->montageBlendOut()};
    for (Montage &montage : m_montages) {
        montage.time += seconds;
        const double length{montage.clip->length};
        if (montage.loop) {
            if (length > 0.0) {
                montage.time = std::fmod(montage.time, length);
            }
        } else if (montage.time >= length - blendOutTime) {
            blendOut(montage, blendOutTime);
        }
        if (montage.fall > 0.0) {
            montage.weight = std::isinf(montage.fall) ? 0.0 : std::max(0.0, montage.weight - montage.fall * seconds);
        } else {
            montage.weight = std::min(1.0, montage.weight + blendInRate() * seconds);
            if (montage.stopWhenIn && montage.weight >= 1.0) {
                blendOut(montage, blendOutTime);
            }
        }
        // An animation that does not loop ends with its timing, blended out
        // or not.
        if (!montage.loop && montage.time >= length) {
            montage.weight = 0.0;
        }
    }
    for (qsizetype i{0}; i < m_montages.size();) {
        if (m_montages.at(i).weight <= 0.0 && (m_montages.at(i).fall > 0.0 || !m_montages.at(i).loop)) {
            m_finished.append(m_montages.at(i).name);
            m_montages.removeAt(i);
        } else {
            ++i;
        }
    }
}

QString FaceAnimator::playing() const
{
    for (auto it{m_montages.crbegin()}; it != m_montages.crend(); ++it) {
        if (it->fall <= 0.0) {
            return it->name;
        }
    }
    return {};
}

QStringList FaceAnimator::takeFinished()
{
    QStringList out;
    out.swap(m_finished);
    return out;
}

FacePose FaceAnimator::pose() const
{
    if (m_rig == nullptr) {
        return {};
    }
    FacePose pose{m_rig->referencePose()};
    if (const FaceClip *base{m_rig->clip(m_base)}) {
        base->sampleInto(pose, m_baseTime);
    }
    double total{0.0};
    for (const Montage &montage : m_montages) {
        total += montage.weight;
    }
    // Weights above 1 together share 1, and the base gets what is left.
    double accumulated{std::max(0.0, 1.0 - total)};
    const double scale{total > 1.0 ? 1.0 / total : 1.0};
    for (const Montage &montage : m_montages) {
        const double weight{montage.weight * scale};
        if (weight <= 0.0) {
            continue;
        }
        accumulated += weight;
        FacePose on{m_rig->referencePose()};
        montage.clip->sampleInto(on, montage.time);
        pose = m_rig->layered(pose, on, static_cast<float>(weight / accumulated));
    }
    return pose;
}

double FaceAnimator::untilChange() const
{
    if (m_rig == nullptr) {
        return never;
    }
    double soonest{never};
    double total{0.0};
    const double blendOutTime{m_rig->montageBlendOut()};
    for (const Montage &montage : m_montages) {
        total += montage.weight;
        if (montage.fall > 0.0 || montage.weight < 1.0) {
            return 0.0;
        }
        soonest = std::min(soonest, montage.clip->untilChange(montage.time, montage.loop));
        if (!montage.loop) {
            soonest = std::min(soonest, std::max(0.0, montage.clip->length - blendOutTime - montage.time));
        }
    }
    if (total < 1.0) {
        if (const FaceClip *base{m_rig->clip(m_base)}) {
            const double rate{m_rig->baseRate()};
            if (rate > 0.0) {
                soonest = std::min(soonest, base->untilChange(m_baseTime, true) / rate);
            }
        }
    }
    return soonest;
}

} // namespace Kerfur
