// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_MEOWLIBRARY_H
#define KERFUR_MEOWLIBRARY_H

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

class QQmlEngine;
class QJSEngine;

namespace Kerfur {

/// The sounds Kerfur meows with, kept in `writableDirectory()`, and the one
/// it plays over and over while angry, kept in the `angry` folder there. A
/// fresh installation has none, and meows in silence until one is added.
///
/// The directory holds the sound files and the defaults record: whatever file
/// in it carries one of `suffixes()` is a meow, so a sound copied in by hand
/// counts from the next start. Meows play them in rounds (see `pick`).
///
/// The web build also takes default sounds from `defaultsFolder()` beside the
/// page: every `meow_<n>` file there is a meow (`isDefaultMeowName`), and an
/// `angry` file is the angry sound (`isDefaultAngryName`). Each default is
/// copied into the directory once, and the record (`defaultsRecordName()`)
/// remembers every default offered: kept, deleted here, or refused. A default
/// deleted here therefore stays deleted on every later visit, until
/// `restoreDefaults` offers it again.
///
/// On the web build the directory is an IndexedDB mount. It is read
/// asynchronously after start up, `ready` stays false until it has been, and
/// every write is refused until then: writing into the mount before the first
/// sync would be overwritten by it.
class MeowLibrary : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Meows)
    QML_SINGLETON

    Q_PROPERTY(bool ready READ isReady NOTIFY readyChanged)
    /// True when files are chosen through the browser rather than a QML
    /// FileDialog, which on the web build has no file system to show.
    Q_PROPERTY(bool browserFiles READ browserFiles CONSTANT)
    /// One map per sound, in file name order: `url`, the file URL, `name`,
    /// the file name, and `isDefault`, true for a default sound kept here.
    Q_PROPERTY(QVariantList sounds READ sounds NOTIFY soundsChanged)
    /// How many default sounds were deleted here. `restoreDefaults` brings
    /// them back.
    Q_PROPERTY(int removedDefaults READ removedDefaults NOTIFY soundsChanged)
    /// `maximumSounds`, for the panel to quote.
    Q_PROPERTY(int soundLimit READ soundLimit CONSTANT)
    /// The sound the angry face plays over and over, or an empty URL while
    /// there is none. There is one at most.
    Q_PROPERTY(QUrl angrySound READ angrySound NOTIFY angrySoundChanged)
    /// True while `angrySound` is the default angry sound kept here.
    Q_PROPERTY(bool angrySoundIsDefault READ angrySoundIsDefault NOTIFY angrySoundChanged)
    /// The last refusal or failure, cleared by the next call that succeeds.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    /// Larger files are refused before they are read.
    static constexpr qsizetype maximumSoundBytes{16 * 1024 * 1024};
    /// Sounds kept at most. Adding one past this is refused.
    static constexpr qsizetype maximumSounds{32};
    /// The longest folder listing read for default sounds.
    static constexpr qsizetype maximumListingBytes{256 * 1024};

    /// The file suffixes taken as sounds, in lower case: the containers both
    /// Qt Multimedia and a browser play.
    static const QStringList &suffixes();

    /// The folder the web build takes its default sounds from, relative to
    /// the page, with its trailing slash.
    static QString defaultsFolder();
    /// The file in the directory that records the defaults offered.
    static QString defaultsRecordName();

    /// The file names a listing of `defaultsFolder()` names: either a JSON
    /// array of names (its `index.json`), or the HTML page a web server
    /// generates for the folder, whose relative links are taken as names.
    /// Names are returned as listed, unchecked.
    static QStringList namesInListing(const QByteArray &listing);

    /// Whether `name` is a plain file name with one of `suffixes()`: no
    /// folder, no leading dot, no control character.
    static bool isPlainSoundName(const QString &name);
    /// Whether `name` names a default meow: `meow_`, a decimal number and one
    /// of `suffixes()`, such as `meow_0.mp3`.
    static bool isDefaultMeowName(const QString &name);
    /// Whether `name` names the default angry sound: `angry` and one of
    /// `suffixes()`, such as `angry.wav`.
    static bool isDefaultAngryName(const QString &name);

    /// `directory` is created on the first write. The web build mounts it on
    /// IndexedDB here, which is why the application has one instance.
    explicit MeowLibrary(const QString &directory, QObject *parent = nullptr);

    /// `meows` under the application data location, or empty when the
    /// platform offers none.
    static QString writableDirectory();

    /// The application's instance, over `writableDirectory()`.
    static MeowLibrary &instance();
    static MeowLibrary *create(QQmlEngine *engine, QJSEngine *scriptEngine);

    bool isReady() const { return m_ready; }
    bool browserFiles() const;
    QVariantList sounds() const { return m_sounds; }
    int removedDefaults() const { return m_removedDefaults; }
    int soundLimit() const { return static_cast<int>(maximumSounds); }
    QUrl angrySound() const { return m_angrySound; }
    bool angrySoundIsDefault() const { return m_angryIsDefault; }
    QString problem() const { return m_problem; }

    /// Copies a local sound file into the directory.
    Q_INVOKABLE bool addFile(const QUrl &file);
    /// `addFile` for each of `files`, reporting the refusals together in
    /// `problem`. Returns how many were added.
    Q_INVOKABLE int addFiles(const QList<QUrl> &files);

    /// Stores `data` as a sound. `fileName` names it, and its suffix must be
    /// one of `suffixes()`. The stored name keeps only lower case ASCII
    /// letters, digits and dashes of the original, and gains a number when
    /// another sound already has it. A copy of a sound already stored is
    /// refused.
    bool addData(const QByteArray &data, const QString &fileName);

    /// The browser's own file picker, on the web build. The file is added
    /// when the person has picked one; elsewhere this only reports that it is
    /// unavailable.
    Q_INVOKABLE void browse();

    /// Deletes one sound, named by the URL `sounds` lists it under. Anything
    /// else is refused. A default sound deleted here is recorded as deleted.
    Q_INVOKABLE bool remove(const QUrl &sound);

    /// Copies a local sound file in as the angry sound, replacing the one
    /// before.
    Q_INVOKABLE bool setAngryFile(const QUrl &file);
    /// Stores `data` as the angry sound, replacing the one before. `fileName`
    /// names it as for `addData`.
    bool setAngryData(const QByteArray &data, const QString &fileName);
    /// `browse` for the angry sound.
    Q_INVOKABLE void browseAngry();
    /// Deletes the angry sound. True when there is none left.
    Q_INVOKABLE bool removeAngrySound();

    /// The next sound to meow with, or an empty URL when there is none.
    ///
    /// Sounds play in rounds. A round plays every sound once, in random
    /// order, and never starts with the sound the previous round ended on, so
    /// the same sound plays twice in a row only when it is the only one. A
    /// sound added during a round joins it, and a deleted one leaves it.
    Q_INVOKABLE QUrl pick();

    /// The defaults in `listed` still to offer, none of them offered here
    /// before: the names that pass `isDefaultMeowName`, without repeats, in
    /// the order of their numbers, at most `maximumSounds` of them, then the
    /// first name listed that passes `isDefaultAngryName`, unless an angry
    /// default was offered here before.
    QStringList defaultsToOffer(const QStringList &listed) const;

    /// Stores the default sound listed as `name`, a meow as `addData` would or
    /// the angry sound as `setAngryData` would, and records it as offered,
    /// kept or refused, so that it is never offered again. An angry default is
    /// refused while another angry sound is chosen. A refusal is logged and
    /// left out of `problem`: nobody asked for this sound. False when it was
    /// not kept, was offered before, or `name` names no default.
    bool addDefault(const QString &name, const QByteArray &data);

    /// Forgets every default that is not kept here, deleted or refused, and
    /// on the web build fetches the defaults again.
    Q_INVOKABLE void restoreDefaults();

signals:
    void readyChanged();
    void soundsChanged();
    void angrySoundChanged();
    void problemChanged();

private slots:
    /// The web build's first read of IndexedDB has finished.
    void applyStorageLoaded(bool loaded);
    void applyStoragePersisted(bool persisted);
    /// The web build has read the listing of `defaultsFolder()`, empty when
    /// there is none.
    void applyDefaultsListing(const QByteArray &listing);
    /// The web build has fetched the default started under `request`.
    /// `status` is one of `DefaultFetch`.
    void applyDefaultFetched(int request, int status, const QByteArray &data);

private:
    /// What the browser reports for one default sound.
    enum DefaultFetch {
        /// The network or the server failed: it is offered again next time.
        DefaultFailed = 0,
        DefaultFetched = 1,
        /// Larger than `maximumSoundBytes`: refused without being read.
        DefaultTooLarge = 2,
    };

    /// Reads the local sound file `file` into `data`, with its name in
    /// `fileName`. On failure, reports it and returns false.
    bool readLocalSound(const QUrl &file, QByteArray &data, QString &fileName);
    /// Whether `data`, named `fileName`, is a sound that can be kept: a known
    /// suffix, not empty, not too large. Fills `refusal` when it is not.
    static bool acceptable(const QByteArray &data, const QString &fileName, QString &refusal);
    /// `fileName` reduced to what a stored name keeps.
    static QString plainNameFor(const QString &fileName);
    /// The folder of the angry sound, or empty without a directory.
    QString angryDirectory() const;
    /// The angry sound found in `angryDirectory()`, or an empty URL.
    QUrl angrySoundOnDisk() const;

    /// The checks and the write `addData` and `addDefault` share. Fills
    /// `stored` with the file name written, or `refusal` with why nothing was.
    bool store(const QByteArray &data, const QString &fileName, QString &stored, QString &refusal);
    /// The checks and the write `setAngryData` and `addDefault` share, as for
    /// `store`. The angry sound written replaces every other.
    bool storeAngry(const QByteArray &data,
                    const QString &fileName,
                    QString &stored,
                    QString &refusal);

    /// The free name `fileName` is stored under, or empty when nothing usable
    /// is left of it.
    QString storedNameFor(const QString &fileName) const;
    /// Whether a stored sound has exactly these bytes.
    bool holds(const QByteArray &data) const;

    /// Records `name` as offered and refused.
    void refuseDefault(const QString &name, const QString &refusal);
    void loadRecord();
    bool writeRecord();
    /// Lists `defaultsFolder()` on the web build. Nothing elsewhere.
    void fetchDefaults();

    bool fail(const QString &problem);
    void succeed();
    void refresh();
    /// Flushes the directory to IndexedDB on the web build. Nothing elsewhere.
    void persist();
    /// `persist`, held back while defaults are still arriving so that the
    /// last of them writes the directory once.
    void persistUnlessFetching();

    QString m_directory;
    /// The absolute path of every sound, in file name order.
    QStringList m_paths;
    QVariantList m_sounds;
    /// The sounds the current round of `pick` has still to play, by path.
    QStringList m_round;
    /// The path `pick` returned last.
    QString m_lastPicked;
    /// The defaults record: one entry per default offered, by listed name.
    /// `{"file": name}` is a meow kept as that file, `{"angry": name}` the
    /// angry sound kept as that file in `angryDirectory()`,
    /// `{"removed": true}` was deleted here, and an empty entry was refused or
    /// replaced.
    QJsonObject m_defaults;
    int m_removedDefaults{0};
    QUrl m_angrySound;
    bool m_angryIsDefault{false};
    QString m_problem;
    bool m_ready{false};
    /// The web build's fetches of defaults: the listing, then each sound by
    /// request.
    bool m_listingDefaults{false};
    QHash<int, QString> m_pendingDefaults;
    int m_defaultRequest{0};
};

} // namespace Kerfur

#endif // KERFUR_MEOWLIBRARY_H
