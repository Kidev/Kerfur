// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_IMAGELIBRARY_H
#define KERFUR_IMAGELIBRARY_H

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "webfolder.h"

class QQmlEngine;
class QJSEngine;

namespace Kerfur {

/// The pictures the face can show in place of itself, kept in
/// `writableDirectory()`, and the one it shows now (`shown`). A fresh
/// installation has none.
///
/// The directory holds the image files and the defaults record: whatever file
/// in it carries one of `suffixes()` is an image, so a picture copied in by
/// hand counts from the next start. A file is only stored once Qt has read
/// its header as an image no larger than `maximumImageSide` on either side.
///
/// The web build also takes default images from `defaultsFolder()` beside the
/// page: every file listed there with one of `suffixes()`. Each default is
/// copied into the directory once, and the record (`defaultsRecordName()`)
/// remembers every default offered: kept, deleted here, or refused. A default
/// deleted here therefore stays deleted on every later visit, until
/// `restoreDefaults` offers it again.
///
/// On the web build the directory is an IndexedDB mount. It is read
/// asynchronously after start up, `ready` stays false until it has been, and
/// every write is refused until then: writing into the mount before the first
/// sync would be overwritten by it.
class ImageLibrary : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Images)
    QML_SINGLETON

    Q_PROPERTY(bool ready READ isReady NOTIFY readyChanged)
    /// True when files are chosen through the browser rather than a QML
    /// FileDialog, which on the web build has no file system to show.
    Q_PROPERTY(bool browserFiles READ browserFiles CONSTANT)
    /// One map per image, in file name order: `url`, the file URL, `name`,
    /// the file name, and `isDefault`, true for a default image kept here.
    Q_PROPERTY(QVariantList images READ images NOTIFY imagesChanged)
    /// How many default images were deleted here. `restoreDefaults` brings
    /// them back.
    Q_PROPERTY(int removedDefaults READ removedDefaults NOTIFY imagesChanged)
    /// `maximumImages`, for the panel to quote.
    Q_PROPERTY(int imageLimit READ imageLimit CONSTANT)
    /// The image the face shows in place of itself, or an empty URL while it
    /// shows itself.
    Q_PROPERTY(QUrl shown READ shown NOTIFY shownChanged)
    /// The last refusal or failure, cleared by the next call that succeeds.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    /// Larger files are refused before they are read.
    static constexpr qsizetype maximumImageBytes{16 * 1024 * 1024};
    /// The widest and tallest image stored. The face shows a few hundred
    /// pixels of it, and a larger one costs memory each time it is shown.
    static constexpr int maximumImageSide{8192};
    /// Images kept at most. Adding one past this is refused.
    static constexpr qsizetype maximumImages{32};
    /// The longest folder listing read for default images.
    static constexpr qsizetype maximumListingBytes{256 * 1024};

    /// The file suffixes taken as images, in lower case.
    static const QStringList &suffixes();

    /// The folder the web build takes its default images from, relative to
    /// the page, with its trailing slash.
    static QString defaultsFolder();
    /// The file in the directory that records the defaults offered.
    static QString defaultsRecordName();

    /// Whether `name` is a plain file name with one of `suffixes()`.
    static bool isPlainImageName(const QString &name);

    /// `directory` is created on the first write. The web build mounts it on
    /// IndexedDB here, which is why the application has one instance.
    explicit ImageLibrary(const QString &directory, QObject *parent = nullptr);

    /// `images` under the application data location, or empty when the
    /// platform offers none.
    static QString writableDirectory();

    /// The application's instance, over `writableDirectory()`.
    static ImageLibrary &instance();
    static ImageLibrary *create(QQmlEngine *engine, QJSEngine *scriptEngine);

    bool isReady() const { return m_ready; }
    bool browserFiles() const;
    QVariantList images() const { return m_images; }
    int removedDefaults() const { return m_removedDefaults; }
    int imageLimit() const { return static_cast<int>(maximumImages); }
    QUrl shown() const { return m_shown; }
    QString problem() const { return m_problem; }

    /// Copies a local image file into the directory.
    Q_INVOKABLE bool addFile(const QUrl &file);
    /// `addFile` for each of `files`, reporting the refusals together in
    /// `problem`. Returns how many were added.
    Q_INVOKABLE int addFiles(const QList<QUrl> &files);

    /// Stores `data` as an image. `fileName` names it, and its suffix must be
    /// one of `suffixes()`. The stored name keeps only lower case ASCII
    /// letters, digits and dashes of the original, and gains a number when
    /// another image already has it. A copy of an image already stored is
    /// refused.
    bool addData(const QByteArray &data, const QString &fileName);

    /// The browser's own file picker, on the web build. The file is added
    /// when the person has picked one; elsewhere this only reports that it is
    /// unavailable.
    Q_INVOKABLE void browse();

    /// Deletes one image, named by the URL `images` lists it under. Anything
    /// else is refused. A default image deleted here is recorded as deleted,
    /// and an image deleted while shown stops being shown.
    Q_INVOKABLE bool remove(const QUrl &image);

    /// An image picked at random, never the one picked before unless it is
    /// the only one, or an empty URL when there is none.
    Q_INVOKABLE QUrl pick();

    /// Shows `image`, one of those `images` lists, in place of the face.
    /// Anything else is refused.
    Q_INVOKABLE bool show(const QUrl &image);
    /// Shows the image `pick` returns. False, and nothing shown, when there is
    /// none.
    Q_INVOKABLE bool showRandom();
    /// Shows the face again.
    Q_INVOKABLE void hide();

    /// The defaults in `listed` still to offer, none of them offered here
    /// before: the names that pass `isPlainImageName`, without repeats, in
    /// the order listed, at most `maximumImages` of them.
    QStringList defaultsToOffer(const QStringList &listed) const;

    /// Stores the default image listed as `name` as `addData` would, and
    /// records it as offered, kept or refused, so that it is never offered
    /// again. A refusal is logged and left out of `problem`: nobody asked for
    /// this image. False when it was not kept, was offered before, or `name`
    /// is no image name.
    bool addDefault(const QString &name, const QByteArray &data);

    /// Forgets every default that is not kept here, deleted or refused, and
    /// on the web build fetches the defaults again.
    Q_INVOKABLE void restoreDefaults();

signals:
    void readyChanged();
    void imagesChanged();
    void shownChanged();
    void problemChanged();

private:
    /// The web build's first read of IndexedDB has finished.
    void applyStorageLoaded(bool loaded);
    void applyStoragePersisted(bool persisted);
    /// The web build has read the listing of `defaultsFolder()`, empty when
    /// there is none.
    void applyDefaultsListing(const QByteArray &listing);
    /// The web build has fetched the default started under `request`. A
    /// failed fetch is offered again on the next visit.
    void applyDefaultFetched(int request, WebFetch status, const QByteArray &data);

    /// Reads the local image file `file` into `data`, with its name in
    /// `fileName`. On failure, reports it and returns false.
    bool readLocalImage(const QUrl &file, QByteArray &data, QString &fileName);
    /// Whether `data`, named `fileName`, is an image that can be kept: a
    /// known suffix, not too large, and a header Qt reads as an image no
    /// larger than `maximumImageSide`. Fills `refusal` when it is not.
    static bool acceptable(const QByteArray &data, const QString &fileName, QString &refusal);
    /// `fileName` reduced to what a stored name keeps.
    static QString plainNameFor(const QString &fileName);

    /// The checks and the write `addData` and `addDefault` share. Fills
    /// `stored` with the file name written, or `refusal` with why nothing was.
    bool store(const QByteArray &data, const QString &fileName, QString &stored, QString &refusal);
    /// The free name `fileName` is stored under, or empty when nothing usable
    /// is left of it.
    QString storedNameFor(const QString &fileName) const;
    /// Whether a stored image has exactly these bytes.
    bool holds(const QByteArray &data) const;
    /// The clean path of a URL `images` lists, or empty for any other URL.
    QString listedPath(const QUrl &image) const;

    /// Records `name` as offered and refused.
    void refuseDefault(const QString &name, const QString &refusal);
    void loadRecord();
    bool writeRecord();
    /// Lists `defaultsFolder()` on the web build. Nothing elsewhere.
    void fetchDefaults();

    bool fail(const QString &problem);
    void succeed();
    void refresh();
    void setShown(const QUrl &shown);
    /// Flushes the directory to IndexedDB on the web build. Nothing elsewhere.
    void persist();
    /// `persist`, held back while defaults are still arriving so that the
    /// last of them writes the directory once.
    void persistUnlessFetching();

    QString m_directory;
    /// The absolute path of every image, in file name order.
    QStringList m_paths;
    QVariantList m_images;
    /// The path `pick` returned last.
    QString m_lastPicked;
    QUrl m_shown;
    /// The defaults record: one entry per default offered, by listed name.
    /// `{"file": name}` is an image kept as that file, `{"removed": true}`
    /// was deleted here, and an empty entry was refused.
    QJsonObject m_defaults;
    int m_removedDefaults{0};
    QString m_problem;
    bool m_ready{false};
    /// The web build's fetches of defaults: the listing, then each image by
    /// request.
    bool m_listingDefaults{false};
    QHash<int, QString> m_pendingDefaults;
    int m_defaultRequest{0};
};

} // namespace Kerfur

#endif // KERFUR_IMAGELIBRARY_H
