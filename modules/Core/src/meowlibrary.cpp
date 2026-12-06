// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "meowlibrary.h"

#include "identitylibrary.h"
#include "webfolder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QVariantMap>

#include <algorithm>
#include <limits>
#include <type_traits>
#include <utility>

#ifdef Q_OS_WASM
#include "browserfile.h"
#endif

namespace Kerfur {

// A default constructor would be preferred by the QML engine over `create`,
// and would make a second library over no directory.
static_assert(!std::is_default_constructible_v<MeowLibrary>);

namespace {

Q_LOGGING_CATEGORY(meowLog, "kerfur.core.meowlibrary")

/// Past this many taken names a sound is refused rather than numbered.
constexpr int maximumNameNumber{10000};

QString localPath(const QUrl &file)
{
    if (file.isLocalFile()) {
        return file.toLocalFile();
    }
    // A bare path handed over from C++ or typed into a binding.
    if (file.scheme().isEmpty()) {
        return file.path();
    }
    return {};
}

/// `suffixes()` as a reader would list them: `.wav, .mp3 or .m4a`.
QString describeSuffixes()
{
    QStringList dotted;
    for (const QString &suffix : MeowLibrary::suffixes()) {
        dotted.append(QLatin1Char('.') + suffix);
    }
    const QString last{dotted.takeLast()};
    return dotted.isEmpty() ? last
                            : dotted.join(QStringLiteral(", ")) + QStringLiteral(" or ") + last;
}

const QString fileKey{QStringLiteral("file")};
const QString angryKey{QStringLiteral("angry")};
const QString removedKey{QStringLiteral("removed")};
const QString defaultsKey{QStringLiteral("defaults")};

/// `meow_<n>.<suffix>`, capturing the number.
const QRegularExpression &defaultMeowPattern()
{
    static const QRegularExpression pattern{QStringLiteral("^meow_([0-9]+)\\.[^.]+$")};
    return pattern;
}

/// The number in a name that passes `isDefaultMeowName`. A number too large
/// to read sorts last.
quint64 defaultMeowNumber(const QString &name)
{
    bool ok{false};
    const quint64 number{defaultMeowPattern().match(name).captured(1).toULongLong(&ok)};
    return ok ? number : std::numeric_limits<quint64>::max();
}

} // namespace

const QStringList &MeowLibrary::suffixes()
{
    static const QStringList suffixes{QStringLiteral("wav"),
                                      QStringLiteral("mp3"),
                                      QStringLiteral("flac"),
                                      QStringLiteral("ogg"),
                                      QStringLiteral("m4a")};
    return suffixes;
}

QString MeowLibrary::defaultsFolder()
{
    return QStringLiteral("assets/sounds/");
}

QString MeowLibrary::defaultsRecordName()
{
    return QStringLiteral("defaults.json");
}

bool MeowLibrary::isPlainSoundName(const QString &name)
{
    return isPlainFileName(name, suffixes());
}

bool MeowLibrary::isDefaultMeowName(const QString &name)
{
    return isPlainSoundName(name) && defaultMeowPattern().match(name).hasMatch();
}

bool MeowLibrary::isDefaultAngryName(const QString &name)
{
    static const QRegularExpression pattern{QStringLiteral("^angry\\.[^.]+$")};
    return isPlainSoundName(name) && pattern.match(name).hasMatch();
}

MeowLibrary::MeowLibrary(const QString &directory, QObject *parent)
    : QObject{parent}, m_directory{directory.isEmpty() ? QString{} : QDir::cleanPath(directory)}
{
#ifdef Q_OS_WASM
    if (!m_directory.isEmpty()) {
        mountBrowserStorage(this, m_directory, [this](bool loaded) { applyStorageLoaded(loaded); });
        return;
    }
#endif
    m_ready = !m_directory.isEmpty();
    loadRecord();
    refresh();
}

QString MeowLibrary::writableDirectory()
{
    const QString appData{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)};
    if (appData.isEmpty()) {
        return {};
    }
    return QDir::cleanPath(appData + QStringLiteral("/meows"));
}

MeowLibrary &MeowLibrary::instance()
{
    static MeowLibrary library{writableDirectory()};
    return library;
}

MeowLibrary *MeowLibrary::create(QQmlEngine *engine, QJSEngine *scriptEngine)
{
    Q_UNUSED(engine)
    Q_UNUSED(scriptEngine)
    // C++ owned: the face and the panel share it.
    QJSEngine::setObjectOwnership(&instance(), QJSEngine::CppOwnership);
    return &instance();
}

bool MeowLibrary::browserFiles() const
{
#ifdef Q_OS_WASM
    return true;
#else
    return false;
#endif
}

bool MeowLibrary::readLocalSound(const QUrl &file, QByteArray &data, QString &fileName)
{
    const QString path{localPath(file)};
    const QFileInfo info{path};
    if (path.isEmpty()) {
        return fail(QStringLiteral("%1 is not a local file.").arg(file.toString()));
    }
    if (!info.isFile()) {
        return fail(QStringLiteral("%1 could not be found.").arg(path));
    }
    if (info.size() > maximumSoundBytes) {
        return fail(QStringLiteral("%1 is larger than %2 MiB.")
                        .arg(info.fileName())
                        .arg(maximumSoundBytes / (1024 * 1024)));
    }
    QFile source{path};
    if (!source.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("%1 could not be opened.").arg(info.fileName()));
    }
    data = source.readAll();
    fileName = info.fileName();
    return true;
}

bool MeowLibrary::addFile(const QUrl &file)
{
    QByteArray data;
    QString fileName;
    return readLocalSound(file, data, fileName) && addData(data, fileName);
}

int MeowLibrary::addFiles(const QList<QUrl> &files)
{
    int added{0};
    QStringList problems;
    for (const QUrl &file : files) {
        if (addFile(file)) {
            ++added;
        } else {
            problems.append(m_problem);
        }
    }
    if (!problems.isEmpty()) {
        fail(problems.join(QLatin1Char(' ')));
    }
    return added;
}

bool MeowLibrary::addData(const QByteArray &data, const QString &fileName)
{
    if (!m_ready && !m_directory.isEmpty()) {
        return fail(QStringLiteral("Stored sounds are still loading. Try again in a moment."));
    }
    QString stored;
    QString refusal;
    if (!store(data, fileName, stored, refusal)) {
        return fail(refusal);
    }

    refresh();
    persist();
#ifdef Q_OS_WASM
    requestDurableBrowserStorage();
#endif
    succeed();
    return true;
}

bool MeowLibrary::store(const QByteArray &data,
                        const QString &fileName,
                        QString &stored,
                        QString &refusal)
{
    const auto refuse = [&refusal](const QString &reason) {
        refusal = reason;
        return false;
    };

    if (m_directory.isEmpty()) {
        return refuse(QStringLiteral("This platform offers no writable location for sounds."));
    }
    if (!acceptable(data, fileName, refusal)) {
        return false;
    }
    const QString shown{QFileInfo{fileName}.fileName()};
    if (m_paths.size() >= maximumSounds) {
        return refuse(
            QStringLiteral("Kerfur keeps at most %1 sounds. Delete one first.").arg(maximumSounds));
    }
    if (holds(data)) {
        return refuse(QStringLiteral("%1 is already one of the sounds.").arg(shown));
    }

    const QString name{storedNameFor(fileName)};
    if (name.isEmpty()) {
        return refuse(QStringLiteral("No free name is left for %1.").arg(shown));
    }
    if (!QDir{}.mkpath(m_directory)) {
        return refuse(QStringLiteral("%1 could not be created.").arg(m_directory));
    }
    const QString path{QDir{m_directory}.absoluteFilePath(name)};
    QSaveFile file{path};
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        return refuse(QStringLiteral("%1 could not be written: %2").arg(path, file.errorString()));
    }

    qCInfo(meowLog) << "added" << path;
    stored = name;
    return true;
}

void MeowLibrary::browse()
{
#ifdef Q_OS_WASM
    QStringList patterns;
    for (const QString &suffix : suffixes()) {
        patterns.append(QStringLiteral("*.") + suffix);
    }
    openBrowserFile(QStringLiteral("Sounds (%1)").arg(patterns.join(QLatin1Char(' '))),
                    [this](const QString &fileName, const QByteArray &content) {
                        // An empty name is a cancelled dialog.
                        if (!fileName.isEmpty()) {
                            addData(content, fileName);
                        }
                    });
#else
    fail(QStringLiteral("Choose the sound with the file dialog."));
#endif
}

bool MeowLibrary::remove(const QUrl &sound)
{
    if (!m_ready) {
        return fail(QStringLiteral("Stored sounds are still loading. Try again in a moment."));
    }
    const QString local{localPath(sound)};
    const QString path{local.isEmpty() ? QString{} : QDir::cleanPath(local)};
    // Only a listed sound is deleted, so a URL from anywhere else cannot reach
    // a file outside the directory.
    if (path.isEmpty() || !m_paths.contains(path)) {
        return fail(QStringLiteral("%1 is not one of the sounds.").arg(sound.fileName()));
    }
    if (!QFile::remove(path)) {
        return fail(QStringLiteral("%1 could not be deleted.").arg(sound.fileName()));
    }
    qCInfo(meowLog) << "removed" << path;

    // A default deleted here is remembered, so that the next visit does not
    // bring it back.
    const QString fileName{QFileInfo{path}.fileName()};
    bool wasDefault{false};
    for (auto entry{m_defaults.begin()}; entry != m_defaults.end(); ++entry) {
        if (entry.value().toObject().value(fileKey).toString() == fileName) {
            entry.value() = QJsonObject{{removedKey, true}};
            wasDefault = true;
        }
    }
    const bool recorded{!wasDefault || writeRecord()};

    refresh();
    persist();
    if (recorded) {
        succeed();
    }
    return true;
}

bool MeowLibrary::acceptable(const QByteArray &data, const QString &fileName, QString &refusal)
{
    const QFileInfo origin{fileName};
    const QString shown{origin.fileName()};
    if (!suffixes().contains(origin.suffix().toLower())) {
        refusal = QStringLiteral("%1 is not a sound Kerfur plays. Choose a %2 file.")
                      .arg(shown, describeSuffixes());
        return false;
    }
    if (data.isEmpty()) {
        refusal = QStringLiteral("%1 is empty.").arg(shown);
        return false;
    }
    if (data.size() > maximumSoundBytes) {
        refusal = QStringLiteral("%1 is larger than %2 MiB.")
                      .arg(shown)
                      .arg(maximumSoundBytes / (1024 * 1024));
        return false;
    }
    return true;
}

QString MeowLibrary::angryDirectory() const
{
    return m_directory.isEmpty() ? QString{} : QDir{m_directory}.absoluteFilePath(QStringLiteral("angry"));
}

bool MeowLibrary::setAngryFile(const QUrl &file)
{
    QByteArray data;
    QString fileName;
    return readLocalSound(file, data, fileName) && setAngryData(data, fileName);
}

bool MeowLibrary::setAngryData(const QByteArray &data, const QString &fileName)
{
    if (!m_ready && !m_directory.isEmpty()) {
        return fail(QStringLiteral("Stored sounds are still loading. Try again in a moment."));
    }
    QString stored;
    QString refusal;
    if (!storeAngry(data, fileName, stored, refusal)) {
        return fail(refusal);
    }

    // A default angry sound replaced by a chosen one is neither offered again
    // nor counted as deleted.
    bool replacedDefault{false};
    for (auto entry{m_defaults.begin()}; entry != m_defaults.end(); ++entry) {
        if (!entry.value().toObject().value(angryKey).toString().isEmpty()) {
            entry.value() = QJsonObject{};
            replacedDefault = true;
        }
    }
    const bool recorded{!replacedDefault || writeRecord()};

    refresh();
    persist();
#ifdef Q_OS_WASM
    requestDurableBrowserStorage();
#endif
    if (recorded) {
        succeed();
    }
    return true;
}

bool MeowLibrary::storeAngry(const QByteArray &data,
                             const QString &fileName,
                             QString &stored,
                             QString &refusal)
{
    const auto refuse = [&refusal](const QString &reason) {
        refusal = reason;
        return false;
    };

    if (m_directory.isEmpty()) {
        return refuse(QStringLiteral("This platform offers no writable location for sounds."));
    }
    if (!acceptable(data, fileName, refusal)) {
        return false;
    }
    const QString folder{angryDirectory()};
    if (!QDir{}.mkpath(folder)) {
        return refuse(QStringLiteral("%1 could not be created.").arg(folder));
    }
    const QString name{plainNameFor(fileName)};
    const QString path{QDir{folder}.absoluteFilePath(name)};
    QSaveFile file{path};
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        return refuse(QStringLiteral("%1 could not be written: %2").arg(path, file.errorString()));
    }
    // One angry sound at a time: whatever else the folder held is replaced.
    const QStringList others{QDir{folder}.entryList(QDir::Files)};
    for (const QString &other : others) {
        if (other != name) {
            QFile::remove(QDir{folder}.absoluteFilePath(other));
        }
    }
    qCInfo(meowLog) << "angry sound" << path;
    stored = name;
    return true;
}

void MeowLibrary::browseAngry()
{
#ifdef Q_OS_WASM
    QStringList patterns;
    for (const QString &suffix : suffixes()) {
        patterns.append(QStringLiteral("*.") + suffix);
    }
    openBrowserFile(QStringLiteral("Sounds (%1)").arg(patterns.join(QLatin1Char(' '))),
                    [this](const QString &fileName, const QByteArray &content) {
                        // An empty name is a cancelled dialog.
                        if (!fileName.isEmpty()) {
                            setAngryData(content, fileName);
                        }
                    });
#else
    fail(QStringLiteral("Choose the sound with the file dialog."));
#endif
}

bool MeowLibrary::removeAngrySound()
{
    if (!m_ready) {
        return fail(QStringLiteral("Stored sounds are still loading. Try again in a moment."));
    }
    if (m_angrySound.isEmpty()) {
        succeed();
        return true;
    }
    const QString removedName{m_angrySound.fileName()};
    const QString folder{angryDirectory()};
    const QStringList files{QDir{folder}.entryList(QDir::Files)};
    for (const QString &name : files) {
        if (!QFile::remove(QDir{folder}.absoluteFilePath(name))) {
            refresh();
            return fail(QStringLiteral("%1 could not be deleted.").arg(name));
        }
    }
    qCInfo(meowLog) << "removed the angry sound";

    // A default deleted here is remembered, so that the next visit does not
    // bring it back.
    bool wasDefault{false};
    for (auto entry{m_defaults.begin()}; entry != m_defaults.end(); ++entry) {
        if (entry.value().toObject().value(angryKey).toString() == removedName) {
            entry.value() = QJsonObject{{removedKey, true}};
            wasDefault = true;
        }
    }
    const bool recorded{!wasDefault || writeRecord()};

    refresh();
    persist();
    if (recorded) {
        succeed();
    }
    return true;
}

QUrl MeowLibrary::angrySoundOnDisk() const
{
    const QString folder{angryDirectory()};
    if (folder.isEmpty()) {
        return {};
    }
    const QFileInfoList entries{
        QDir{folder}.entryInfoList(QDir::Files | QDir::Readable, QDir::Name)};
    for (const QFileInfo &entry : entries) {
        if (suffixes().contains(entry.suffix().toLower())) {
            return QUrl::fromLocalFile(QDir::cleanPath(entry.absoluteFilePath()));
        }
    }
    return {};
}

QUrl MeowLibrary::pick()
{
    if (m_paths.isEmpty()) {
        return {};
    }
    const auto otherThanLast{[this](const QStringList &paths) {
        QStringList others{paths};
        others.removeAll(m_lastPicked);
        return others;
    }};

    QStringList candidates{otherThanLast(m_round)};
    if (candidates.isEmpty()) {
        // The round is over. What it may still hold is the sound just played,
        // which has played in it.
        m_round = m_paths;
        candidates = otherThanLast(m_round);
        if (candidates.isEmpty()) {
            candidates = m_round;
        }
    }
    const int index{QRandomGenerator::global()->bounded(static_cast<int>(candidates.size()))};
    m_lastPicked = candidates.at(index);
    m_round.removeOne(m_lastPicked);
    return QUrl::fromLocalFile(m_lastPicked);
}

QStringList MeowLibrary::defaultsToOffer(const QStringList &listed) const
{
    const QStringList recorded{m_defaults.keys()};
    bool angryOffered{std::any_of(recorded.cbegin(), recorded.cend(), isDefaultAngryName)};

    QStringList offered;
    QString angry;
    for (const QString &name : listed) {
        if (m_defaults.contains(name)) {
            continue;
        }
        if (isDefaultMeowName(name)) {
            if (!offered.contains(name)) {
                offered.append(name);
            }
        } else if (!angryOffered && isDefaultAngryName(name)) {
            angry = name;
            angryOffered = true;
        }
    }
    std::stable_sort(offered.begin(),
                     offered.end(),
                     [](const QString &first, const QString &second) {
                         return defaultMeowNumber(first) < defaultMeowNumber(second);
                     });
    if (offered.size() > maximumSounds) {
        offered.resize(maximumSounds);
    }
    if (!angry.isEmpty()) {
        offered.append(angry);
    }
    return offered;
}

bool MeowLibrary::addDefault(const QString &name, const QByteArray &data)
{
    const bool angry{isDefaultAngryName(name)};
    if (!m_ready || (!angry && !isDefaultMeowName(name)) || m_defaults.contains(name)) {
        return false;
    }
    QString stored;
    QString refusal;
    if (angry && !m_angrySound.isEmpty()) {
        refusal = QStringLiteral("Another angry sound is chosen.");
    } else if (angry ? storeAngry(data, name, stored, refusal)
                     : store(data, name, stored, refusal)) {
        m_defaults.insert(name, QJsonObject{{angry ? angryKey : fileKey, stored}});
        writeRecord();
        refresh();
        persistUnlessFetching();
        return true;
    }
    refuseDefault(name, refusal);
    return false;
}

void MeowLibrary::restoreDefaults()
{
    if (!m_ready) {
        fail(QStringLiteral("Stored sounds are still loading. Try again in a moment."));
        return;
    }
    const QSet<QString> present{m_paths.cbegin(), m_paths.cend()};
    const QDir directory{m_directory};
    const QString angryName{m_angrySound.fileName()};
    QJsonObject kept;
    for (auto entry{m_defaults.constBegin()}; entry != m_defaults.constEnd(); ++entry) {
        const QJsonObject state{entry.value().toObject()};
        const QString file{state.value(fileKey).toString()};
        const QString angry{state.value(angryKey).toString()};
        if ((!file.isEmpty() &&
             present.contains(QDir::cleanPath(directory.absoluteFilePath(file)))) ||
            (!angry.isEmpty() && angry == angryName)) {
            kept.insert(entry.key(), entry.value());
        }
    }
    if (kept != m_defaults) {
        m_defaults = kept;
        if (!writeRecord()) {
            return;
        }
        refresh();
        persist();
    }
    succeed();
    fetchDefaults();
}

void MeowLibrary::applyStorageLoaded(bool loaded)
{
    if (!loaded) {
        // Still usable for this session, only not across a reload.
        fail(QStringLiteral("Browser storage is unavailable. Sounds added now are forgotten on "
                            "reload."));
    }
    m_ready = true;
    loadRecord();
    emit readyChanged();
    refresh();
    fetchDefaults();
}

void MeowLibrary::applyStoragePersisted(bool persisted)
{
    if (!persisted) {
        fail(QStringLiteral("The browser refused to store the change. It lasts until reload."));
    }
}

void MeowLibrary::applyDefaultsListing(const QByteArray &listing)
{
    m_listingDefaults = false;
#ifdef Q_OS_WASM
    const QStringList names{defaultsToOffer(namesInListing(listing))};
    if (!names.isEmpty()) {
        qCInfo(meowLog) << "fetching default sounds" << names;
    }
    for (const QString &name : names) {
        const int request{++m_defaultRequest};
        m_pendingDefaults.insert(request, name);
        fetchWebFile(this,
                     defaultsFolder(),
                     name,
                     maximumSoundBytes,
                     [this, request](WebFetch status, const QByteArray &data) {
                         applyDefaultFetched(request, status, data);
                     });
    }
#else
    Q_UNUSED(listing)
#endif
}

void MeowLibrary::applyDefaultFetched(int request, WebFetch status, const QByteArray &data)
{
    // Still pending while it is stored, so that only the last default to
    // arrive writes the directory.
    const QString name{m_pendingDefaults.value(request)};
    if (name.isEmpty()) {
        return;
    }
    switch (status) {
    case WebFetch::Fetched:
        addDefault(name, data);
        break;
    case WebFetch::TooLarge:
        refuseDefault(name,
                      QStringLiteral("%1 is larger than %2 MiB.")
                          .arg(name)
                          .arg(maximumSoundBytes / (1024 * 1024)));
        break;
    case WebFetch::Failed:
        // Offered again on the next visit.
        break;
    }
    m_pendingDefaults.remove(request);
    if (m_pendingDefaults.isEmpty()) {
        persist();
    }
}

QString MeowLibrary::plainNameFor(const QString &fileName)
{
    const QFileInfo origin{fileName};
    QString base{IdentityLibrary::idFor(origin.completeBaseName())};
    if (base.isEmpty()) {
        // Nothing usable is left of the original name.
        base = QStringLiteral("meow");
    }
    return base + QLatin1Char('.') + origin.suffix().toLower();
}

QString MeowLibrary::storedNameFor(const QString &fileName) const
{
    const QFileInfo plain{plainNameFor(fileName)};
    const QString base{plain.completeBaseName()};
    const QString suffix{plain.suffix()};

    const QDir directory{m_directory};
    QString name{plain.fileName()};
    for (int number{2}; QFileInfo::exists(directory.absoluteFilePath(name)); ++number) {
        if (number > maximumNameNumber) {
            return {};
        }
        name = QStringLiteral("%1-%2.%3").arg(base).arg(number).arg(suffix);
    }
    return name;
}

bool MeowLibrary::holds(const QByteArray &data) const
{
    for (const QString &path : m_paths) {
        if (QFileInfo{path}.size() != data.size()) {
            continue;
        }
        QFile file{path};
        if (file.open(QIODevice::ReadOnly) && file.readAll() == data) {
            return true;
        }
    }
    return false;
}

void MeowLibrary::refuseDefault(const QString &name, const QString &refusal)
{
    if (m_defaults.contains(name)) {
        return;
    }
    qCInfo(meowLog) << "default sound" << name << "not kept:" << refusal;
    m_defaults.insert(name, QJsonObject{});
    writeRecord();
    persistUnlessFetching();
}

void MeowLibrary::loadRecord()
{
    m_defaults = {};
    if (m_directory.isEmpty()) {
        return;
    }
    QFile file{QDir{m_directory}.absoluteFilePath(defaultsRecordName())};
    if (!file.exists()) {
        return;
    }
    QJsonParseError error{};
    const QJsonDocument document{
        QJsonDocument::fromJson(file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{},
                                &error)};
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        // Every default is then offered again; the copies already kept are
        // refused as such.
        qCWarning(meowLog) << file.fileName() << "cannot be read, defaults are offered again";
        return;
    }
    m_defaults = document.object().value(defaultsKey).toObject();
}

bool MeowLibrary::writeRecord()
{
    if (m_directory.isEmpty() || !QDir{}.mkpath(m_directory)) {
        return fail(QStringLiteral("%1 could not be created.").arg(m_directory));
    }
    const QString path{QDir{m_directory}.absoluteFilePath(defaultsRecordName())};
    const QByteArray content{
        QJsonDocument{QJsonObject{{defaultsKey, m_defaults}}}.toJson(QJsonDocument::Indented)};
    QSaveFile file{path};
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() ||
        !file.commit()) {
        return fail(QStringLiteral("%1 could not be written: %2").arg(path, file.errorString()));
    }
    return true;
}

void MeowLibrary::fetchDefaults()
{
#ifdef Q_OS_WASM
    if (m_listingDefaults || !m_pendingDefaults.isEmpty()) {
        return;
    }
    m_listingDefaults = true;
    listWebFolder(this, defaultsFolder(), maximumListingBytes, [this](const QByteArray &listing) {
        applyDefaultsListing(listing);
    });
#endif
}

bool MeowLibrary::fail(const QString &problem)
{
    qCInfo(meowLog) << problem;
    if (m_problem != problem) {
        m_problem = problem;
        emit problemChanged();
    }
    return false;
}

void MeowLibrary::succeed()
{
    if (!m_problem.isEmpty()) {
        m_problem.clear();
        emit problemChanged();
    }
}

void MeowLibrary::refresh()
{
    const QUrl angrySound{angrySoundOnDisk()};
    const QString angryName{angrySound.fileName()};
    QStringList paths;
    if (!m_directory.isEmpty()) {
        const QFileInfoList entries{
            QDir{m_directory}.entryInfoList(QDir::Files | QDir::Readable, QDir::Name)};
        for (const QFileInfo &entry : entries) {
            if (suffixes().contains(entry.suffix().toLower())) {
                paths.append(QDir::cleanPath(entry.absoluteFilePath()));
            }
        }
    }

    // A kept default whose file is gone was deleted by hand, and counts as
    // deleted here.
    QSet<QString> defaultFiles;
    int removed{0};
    bool angryDefault{false};
    const QDir directory{m_directory};
    for (auto entry{m_defaults.constBegin()}; entry != m_defaults.constEnd(); ++entry) {
        const QJsonObject state{entry.value().toObject()};
        const QString angry{state.value(angryKey).toString()};
        if (!angry.isEmpty()) {
            if (angry == angryName) {
                angryDefault = true;
            } else {
                ++removed;
            }
            continue;
        }
        const QString file{state.value(fileKey).toString()};
        const QString path{file.isEmpty() ? QString{}
                                          : QDir::cleanPath(directory.absoluteFilePath(file))};
        if (!path.isEmpty() && paths.contains(path)) {
            defaultFiles.insert(path);
        } else if (state.value(removedKey).toBool() || !path.isEmpty()) {
            ++removed;
        }
    }
    if (angrySound != m_angrySound || angryDefault != m_angryIsDefault) {
        m_angrySound = angrySound;
        m_angryIsDefault = angryDefault;
        emit angrySoundChanged();
    }

    QVariantList sounds;
    sounds.reserve(paths.size());
    for (const QString &path : std::as_const(paths)) {
        sounds.append(QVariantMap{
            {QStringLiteral("url"), QUrl::fromLocalFile(path).toString()},
            {QStringLiteral("name"), QFileInfo{path}.fileName()},
            {QStringLiteral("isDefault"), defaultFiles.contains(path)},
        });
    }
    if (sounds == m_sounds && removed == m_removedDefaults) {
        return;
    }
    // A sound new to the directory has yet to play in the current round.
    QStringList round;
    for (const QString &path : std::as_const(paths)) {
        if (m_round.contains(path) || !m_paths.contains(path)) {
            round.append(path);
        }
    }
    m_round = round;
    m_paths = paths;
    m_sounds = sounds;
    m_removedDefaults = removed;
    emit soundsChanged();
}

void MeowLibrary::persist()
{
#ifdef Q_OS_WASM
    persistBrowserStorage(this, m_directory, [this](bool persisted) {
        applyStoragePersisted(persisted);
    });
#endif
}

void MeowLibrary::persistUnlessFetching()
{
    if (m_pendingDefaults.isEmpty()) {
        persist();
    }
}

} // namespace Kerfur
