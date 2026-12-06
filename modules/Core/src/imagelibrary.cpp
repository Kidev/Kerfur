// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "imagelibrary.h"

#include "identitylibrary.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJSEngine>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QSize>
#include <QStandardPaths>
#include <QVariantMap>

#include <type_traits>
#include <utility>

#ifdef Q_OS_WASM
#include "browserfile.h"
#endif

namespace Kerfur {

// A default constructor would be preferred by the QML engine over `create`,
// and would make a second library over no directory.
static_assert(!std::is_default_constructible_v<ImageLibrary>);

namespace {

Q_LOGGING_CATEGORY(imageLog, "kerfur.core.imagelibrary")

/// Past this many taken names an image is refused rather than numbered.
constexpr int maximumNameNumber{10000};

const QString fileKey{QStringLiteral("file")};
const QString removedKey{QStringLiteral("removed")};
const QString defaultsKey{QStringLiteral("defaults")};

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

/// `suffixes()` as a reader would list them: `.png, .jpg or .gif`.
QString describeSuffixes()
{
    QStringList dotted;
    for (const QString &suffix : ImageLibrary::suffixes()) {
        dotted.append(QLatin1Char('.') + suffix);
    }
    const QString last{dotted.takeLast()};
    return dotted.isEmpty() ? last
                            : dotted.join(QStringLiteral(", ")) + QStringLiteral(" or ") + last;
}

QString loadingRefusal()
{
    return QStringLiteral("Stored images are still loading. Try again in a moment.");
}

} // namespace

const QStringList &ImageLibrary::suffixes()
{
    static const QStringList suffixes{QStringLiteral("png"),
                                      QStringLiteral("jpg"),
                                      QStringLiteral("jpeg"),
                                      QStringLiteral("webp"),
                                      QStringLiteral("gif"),
                                      QStringLiteral("bmp")};
    return suffixes;
}

QString ImageLibrary::defaultsFolder()
{
    return QStringLiteral("assets/img/");
}

QString ImageLibrary::defaultsRecordName()
{
    return QStringLiteral("defaults.json");
}

bool ImageLibrary::isPlainImageName(const QString &name)
{
    return isPlainFileName(name, suffixes());
}

ImageLibrary::ImageLibrary(const QString &directory, QObject *parent)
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

QString ImageLibrary::writableDirectory()
{
    const QString appData{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)};
    if (appData.isEmpty()) {
        return {};
    }
    return QDir::cleanPath(appData + QStringLiteral("/images"));
}

ImageLibrary &ImageLibrary::instance()
{
    static ImageLibrary library{writableDirectory()};
    return library;
}

ImageLibrary *ImageLibrary::create(QQmlEngine *engine, QJSEngine *scriptEngine)
{
    Q_UNUSED(engine)
    Q_UNUSED(scriptEngine)
    // C++ owned: the face, the panel and the shortcuts share it.
    QJSEngine::setObjectOwnership(&instance(), QJSEngine::CppOwnership);
    return &instance();
}

bool ImageLibrary::browserFiles() const
{
#ifdef Q_OS_WASM
    return true;
#else
    return false;
#endif
}

bool ImageLibrary::readLocalImage(const QUrl &file, QByteArray &data, QString &fileName)
{
    const QString path{localPath(file)};
    const QFileInfo info{path};
    if (path.isEmpty()) {
        return fail(QStringLiteral("%1 is not a local file.").arg(file.toString()));
    }
    if (!info.isFile()) {
        return fail(QStringLiteral("%1 could not be found.").arg(path));
    }
    if (info.size() > maximumImageBytes) {
        return fail(QStringLiteral("%1 is larger than %2 MiB.")
                        .arg(info.fileName())
                        .arg(maximumImageBytes / (1024 * 1024)));
    }
    QFile source{path};
    if (!source.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("%1 could not be opened.").arg(info.fileName()));
    }
    data = source.readAll();
    fileName = info.fileName();
    return true;
}

bool ImageLibrary::addFile(const QUrl &file)
{
    QByteArray data;
    QString fileName;
    return readLocalImage(file, data, fileName) && addData(data, fileName);
}

int ImageLibrary::addFiles(const QList<QUrl> &files)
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

bool ImageLibrary::addData(const QByteArray &data, const QString &fileName)
{
    if (!m_ready && !m_directory.isEmpty()) {
        return fail(loadingRefusal());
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

bool ImageLibrary::store(const QByteArray &data,
                         const QString &fileName,
                         QString &stored,
                         QString &refusal)
{
    const auto refuse = [&refusal](const QString &reason) {
        refusal = reason;
        return false;
    };

    if (m_directory.isEmpty()) {
        return refuse(QStringLiteral("This platform offers no writable location for images."));
    }
    if (!acceptable(data, fileName, refusal)) {
        return false;
    }
    const QString shown{QFileInfo{fileName}.fileName()};
    if (m_paths.size() >= maximumImages) {
        return refuse(
            QStringLiteral("Kerfur keeps at most %1 images. Delete one first.").arg(maximumImages));
    }
    if (holds(data)) {
        return refuse(QStringLiteral("%1 is already one of the images.").arg(shown));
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

    qCInfo(imageLog) << "added" << path;
    stored = name;
    return true;
}

void ImageLibrary::browse()
{
#ifdef Q_OS_WASM
    QStringList patterns;
    for (const QString &suffix : suffixes()) {
        patterns.append(QStringLiteral("*.") + suffix);
    }
    openBrowserFile(QStringLiteral("Images (%1)").arg(patterns.join(QLatin1Char(' '))),
                    [this](const QString &fileName, const QByteArray &content) {
                        // An empty name is a cancelled dialog.
                        if (!fileName.isEmpty()) {
                            addData(content, fileName);
                        }
                    });
#else
    fail(QStringLiteral("Choose the image with the file dialog."));
#endif
}

bool ImageLibrary::remove(const QUrl &image)
{
    if (!m_ready) {
        return fail(loadingRefusal());
    }
    // Only a listed image is deleted, so a URL from anywhere else cannot reach
    // a file outside the directory.
    const QString path{listedPath(image)};
    if (path.isEmpty()) {
        return fail(QStringLiteral("%1 is not one of the images.").arg(image.fileName()));
    }
    if (!QFile::remove(path)) {
        return fail(QStringLiteral("%1 could not be deleted.").arg(image.fileName()));
    }
    qCInfo(imageLog) << "removed" << path;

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

bool ImageLibrary::acceptable(const QByteArray &data, const QString &fileName, QString &refusal)
{
    const QFileInfo origin{fileName};
    const QString shown{origin.fileName()};
    if (!suffixes().contains(origin.suffix().toLower())) {
        refusal = QStringLiteral("%1 is not an image Kerfur shows. Choose a %2 file.")
                      .arg(shown, describeSuffixes());
        return false;
    }
    if (data.isEmpty()) {
        refusal = QStringLiteral("%1 is empty.").arg(shown);
        return false;
    }
    if (data.size() > maximumImageBytes) {
        refusal = QStringLiteral("%1 is larger than %2 MiB.")
                      .arg(shown)
                      .arg(maximumImageBytes / (1024 * 1024));
        return false;
    }

    // Only the header is read: enough to know the format and the size, and
    // nothing is decoded that a hostile file could make expensive.
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader{&buffer};
    reader.setDecideFormatFromContent(true);
    const bool readable{reader.canRead()};
    const QSize size{readable ? reader.size() : QSize{}};
    if (!readable || !size.isValid() || size.isEmpty()) {
        refusal = QStringLiteral("%1 could not be read as an image.").arg(shown);
        return false;
    }
    if (size.width() > maximumImageSide || size.height() > maximumImageSide) {
        refusal = QStringLiteral("%1 is %2 by %3 pixels. Kerfur takes images up to %4 pixels "
                                 "on each side.")
                      .arg(shown)
                      .arg(size.width())
                      .arg(size.height())
                      .arg(maximumImageSide);
        return false;
    }
    return true;
}

QUrl ImageLibrary::pick()
{
    if (m_paths.isEmpty()) {
        return {};
    }
    QStringList candidates{m_paths};
    if (candidates.size() > 1) {
        candidates.removeAll(m_lastPicked);
    }
    const int index{QRandomGenerator::global()->bounded(static_cast<int>(candidates.size()))};
    m_lastPicked = candidates.at(index);
    return QUrl::fromLocalFile(m_lastPicked);
}

bool ImageLibrary::show(const QUrl &image)
{
    const QString path{listedPath(image)};
    if (path.isEmpty()) {
        return fail(QStringLiteral("%1 is not one of the images.").arg(image.fileName()));
    }
    m_lastPicked = path;
    setShown(QUrl::fromLocalFile(path));
    succeed();
    return true;
}

bool ImageLibrary::showRandom()
{
    const QUrl image{pick()};
    if (image.isEmpty()) {
        qCInfo(imageLog) << "no image to show";
        return false;
    }
    setShown(image);
    return true;
}

void ImageLibrary::hide()
{
    setShown({});
}

QStringList ImageLibrary::defaultsToOffer(const QStringList &listed) const
{
    QStringList offered;
    for (const QString &name : listed) {
        if (offered.size() >= maximumImages) {
            break;
        }
        if (!m_defaults.contains(name) && isPlainImageName(name) && !offered.contains(name)) {
            offered.append(name);
        }
    }
    return offered;
}

bool ImageLibrary::addDefault(const QString &name, const QByteArray &data)
{
    if (!m_ready || !isPlainImageName(name) || m_defaults.contains(name)) {
        return false;
    }
    QString stored;
    QString refusal;
    if (store(data, name, stored, refusal)) {
        m_defaults.insert(name, QJsonObject{{fileKey, stored}});
        writeRecord();
        refresh();
        persistUnlessFetching();
        return true;
    }
    refuseDefault(name, refusal);
    return false;
}

void ImageLibrary::restoreDefaults()
{
    if (!m_ready) {
        fail(loadingRefusal());
        return;
    }
    const QSet<QString> present{m_paths.cbegin(), m_paths.cend()};
    const QDir directory{m_directory};
    QJsonObject kept;
    for (auto entry{m_defaults.constBegin()}; entry != m_defaults.constEnd(); ++entry) {
        const QString file{entry.value().toObject().value(fileKey).toString()};
        if (!file.isEmpty() && present.contains(QDir::cleanPath(directory.absoluteFilePath(file)))) {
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

void ImageLibrary::applyStorageLoaded(bool loaded)
{
    if (!loaded) {
        // Still usable for this session, only not across a reload.
        fail(QStringLiteral("Browser storage is unavailable. Images added now are forgotten on "
                            "reload."));
    }
    m_ready = true;
    loadRecord();
    emit readyChanged();
    refresh();
    fetchDefaults();
}

void ImageLibrary::applyStoragePersisted(bool persisted)
{
    if (!persisted) {
        fail(QStringLiteral("The browser refused to store the change. It lasts until reload."));
    }
}

void ImageLibrary::applyDefaultsListing(const QByteArray &listing)
{
    m_listingDefaults = false;
#ifdef Q_OS_WASM
    const QStringList names{defaultsToOffer(namesInListing(listing))};
    if (!names.isEmpty()) {
        qCInfo(imageLog) << "fetching default images" << names;
    }
    for (const QString &name : names) {
        const int request{++m_defaultRequest};
        m_pendingDefaults.insert(request, name);
        fetchWebFile(this,
                     defaultsFolder(),
                     name,
                     maximumImageBytes,
                     [this, request](WebFetch status, const QByteArray &data) {
                         applyDefaultFetched(request, status, data);
                     });
    }
#else
    Q_UNUSED(listing)
#endif
}

void ImageLibrary::applyDefaultFetched(int request, WebFetch status, const QByteArray &data)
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
                          .arg(maximumImageBytes / (1024 * 1024)));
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

QString ImageLibrary::plainNameFor(const QString &fileName)
{
    const QFileInfo origin{fileName};
    QString base{IdentityLibrary::idFor(origin.completeBaseName())};
    if (base.isEmpty()) {
        // Nothing usable is left of the original name.
        base = QStringLiteral("image");
    }
    return base + QLatin1Char('.') + origin.suffix().toLower();
}

QString ImageLibrary::storedNameFor(const QString &fileName) const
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

bool ImageLibrary::holds(const QByteArray &data) const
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

QString ImageLibrary::listedPath(const QUrl &image) const
{
    const QString local{localPath(image)};
    const QString path{local.isEmpty() ? QString{} : QDir::cleanPath(local)};
    return m_paths.contains(path) ? path : QString{};
}

void ImageLibrary::refuseDefault(const QString &name, const QString &refusal)
{
    if (m_defaults.contains(name)) {
        return;
    }
    qCInfo(imageLog) << "default image" << name << "not kept:" << refusal;
    m_defaults.insert(name, QJsonObject{});
    writeRecord();
    persistUnlessFetching();
}

void ImageLibrary::loadRecord()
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
        qCWarning(imageLog) << file.fileName() << "cannot be read, defaults are offered again";
        return;
    }
    m_defaults = document.object().value(defaultsKey).toObject();
}

bool ImageLibrary::writeRecord()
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

void ImageLibrary::fetchDefaults()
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

bool ImageLibrary::fail(const QString &problem)
{
    qCInfo(imageLog) << problem;
    if (m_problem != problem) {
        m_problem = problem;
        emit problemChanged();
    }
    return false;
}

void ImageLibrary::succeed()
{
    if (!m_problem.isEmpty()) {
        m_problem.clear();
        emit problemChanged();
    }
}

void ImageLibrary::refresh()
{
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
    const QDir directory{m_directory};
    for (auto entry{m_defaults.constBegin()}; entry != m_defaults.constEnd(); ++entry) {
        const QJsonObject state{entry.value().toObject()};
        const QString file{state.value(fileKey).toString()};
        const QString path{file.isEmpty() ? QString{}
                                          : QDir::cleanPath(directory.absoluteFilePath(file))};
        if (!path.isEmpty() && paths.contains(path)) {
            defaultFiles.insert(path);
        } else if (state.value(removedKey).toBool() || !path.isEmpty()) {
            ++removed;
        }
    }

    // An image that is gone is no longer shown.
    if (!m_shown.isEmpty() && !paths.contains(QDir::cleanPath(m_shown.toLocalFile()))) {
        setShown({});
    }

    QVariantList images;
    images.reserve(paths.size());
    for (const QString &path : std::as_const(paths)) {
        images.append(QVariantMap{
            {QStringLiteral("url"), QUrl::fromLocalFile(path).toString()},
            {QStringLiteral("name"), QFileInfo{path}.fileName()},
            {QStringLiteral("isDefault"), defaultFiles.contains(path)},
        });
    }
    if (images == m_images && removed == m_removedDefaults) {
        return;
    }
    m_paths = paths;
    m_images = images;
    m_removedDefaults = removed;
    emit imagesChanged();
}

void ImageLibrary::setShown(const QUrl &shown)
{
    if (m_shown == shown) {
        return;
    }
    m_shown = shown;
    emit shownChanged();
}

void ImageLibrary::persist()
{
#ifdef Q_OS_WASM
    persistBrowserStorage(this, m_directory, [this](bool persisted) {
        applyStoragePersisted(persisted);
    });
#endif
}

void ImageLibrary::persistUnlessFetching()
{
    if (m_pendingDefaults.isEmpty()) {
        persist();
    }
}

} // namespace Kerfur
