// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "skillstore.h"

#include <QLoggingCategory>
#include <QStandardPaths>

#ifdef Q_OS_WASM
#include "webfolder.h"
#endif

namespace Kerfur {

namespace {

Q_LOGGING_CATEGORY(storeLog, "kerfur.skills.store")

} // namespace

SkillStore::SkillStore(QObject *parent)
    : QObject{parent}
    , m_directory{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                  + QStringLiteral("/skill-store")}
{}

SkillStore &SkillStore::instance()
{
    static SkillStore store;
    return store;
}

QString SkillStore::skillsDirectory() const
{
    return m_directory + QStringLiteral("/skills");
}

void SkillStore::open()
{
    if (m_open || m_opening) {
        return;
    }
    m_opening = true;
#ifdef Q_OS_WASM
    // Mounted on IndexedDB and read back once. A write before that read
    // completes would be overwritten by it, which is why nothing reads or
    // writes the store before `opened`.
    mountBrowserStorage(this, m_directory, [this](bool loaded) { applyLoaded(loaded); });
#else
    QMetaObject::invokeMethod(this, "applyLoaded", Qt::QueuedConnection, Q_ARG(bool, true));
#endif
}

void SkillStore::applyLoaded(bool loaded)
{
    m_open = true;
    m_opening = false;
    if (loaded) {
        qCInfo(storeLog) << "skill store at" << m_directory;
    } else {
        qCWarning(storeLog) << "skill store at" << m_directory << "lasts this session only";
    }
    emit opened(loaded);
}

void SkillStore::persist()
{
#ifdef Q_OS_WASM
    if (m_open) {
        persistBrowserStorage(this, m_directory, {});
    }
#endif
}

void SkillStore::requestDurable()
{
#ifdef Q_OS_WASM
    requestDurableBrowserStorage();
#endif
}

} // namespace Kerfur
