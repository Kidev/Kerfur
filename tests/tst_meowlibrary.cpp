// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "meowlibrary.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantMap>

using namespace Kerfur;

namespace {

/// Bytes standing for a sound. The library never decodes what it stores, so
/// any bytes do, and `seed` keeps two of them apart.
QByteArray soundBytes(int seed)
{
    return QByteArrayLiteral("RIFF meow ") + QByteArray::number(seed);
}

void writeFile(const QString &path, const QByteArray &contents)
{
    QDir{}.mkpath(QFileInfo{path}.absolutePath());
    QFile file{path};
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
    QCOMPARE(file.write(contents), static_cast<qint64>(contents.size()));
}

QStringList namesOf(const MeowLibrary &library)
{
    QStringList names;
    for (const QVariant &sound : library.sounds()) {
        names.append(sound.toMap().value(QStringLiteral("name")).toString());
    }
    return names;
}

QStringList defaultNamesOf(const MeowLibrary &library)
{
    QStringList names;
    for (const QVariant &sound : library.sounds()) {
        const QVariantMap map{sound.toMap()};
        if (map.value(QStringLiteral("isDefault")).toBool()) {
            names.append(map.value(QStringLiteral("name")).toString());
        }
    }
    return names;
}

QUrl urlNamed(const MeowLibrary &library, const QString &name)
{
    for (const QVariant &sound : library.sounds()) {
        const QVariantMap map{sound.toMap()};
        if (map.value(QStringLiteral("name")).toString() == name) {
            return QUrl{map.value(QStringLiteral("url")).toString()};
        }
    }
    return {};
}

QUrl urlOf(const MeowLibrary &library, int index)
{
    return QUrl{library.sounds().at(index).toMap().value(QStringLiteral("url")).toString()};
}

} // namespace

class TestMeowLibrary : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Test mode moves the application data location under ~/.qttest, so
        // the sounds of a real installation are never touched.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("kidev"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_meowlibrary"));
    }

    void startsEmptyAndPicksNothing()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(library.isReady());
        QVERIFY(library.sounds().isEmpty());
        QVERIFY(library.pick().isEmpty());
        QVERIFY(library.problem().isEmpty());
    }

    void writableDirectoryIsUnderApplicationData()
    {
        const QString appData{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)};
        QCOMPARE(MeowLibrary::writableDirectory(),
                 QDir::cleanPath(appData + QStringLiteral("/meows")));
    }

    void addsASoundUnderACleanName()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QSignalSpy changed{&library, &MeowLibrary::soundsChanged};

        QVERIFY(library.addData(soundBytes(1), QStringLiteral("../Big Miaou.WAV")));

        QCOMPARE(changed.count(), 1);
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("big-miaou.wav")});
        const QString stored{
            QDir{directory.path()}.absoluteFilePath(QStringLiteral("big-miaou.wav"))};
        QFile file{stored};
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), soundBytes(1));
        QCOMPARE(urlOf(library, 0), QUrl::fromLocalFile(stored));
    }

    void namesASoundWithNothingUsableInItsName()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(library.addData(soundBytes(1), QStringLiteral("???.mp3")));

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("meow.mp3")});
    }

    void numbersASecondSoundOfTheSameName()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(library.addData(soundBytes(1), QStringLiteral("meow.wav")));
        QVERIFY(library.addData(soundBytes(2), QStringLiteral("meow.wav")));
        QVERIFY(library.addData(soundBytes(3), QStringLiteral("meow.wav")));

        QCOMPARE(namesOf(library),
                 (QStringList{QStringLiteral("meow-2.wav"),
                              QStringLiteral("meow-3.wav"),
                              QStringLiteral("meow.wav")}));
    }

    void refusesAnUnknownSuffix()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(!library.addData(soundBytes(1), QStringLiteral("meow.exe")));
        QVERIFY(!library.addData(soundBytes(1), QStringLiteral("meow")));

        QVERIFY(library.sounds().isEmpty());
        QVERIFY(QDir{directory.path()}.isEmpty());
        QVERIFY(library.problem().contains(QStringLiteral(".wav")));
    }

    void acceptsEverySuffixItNames()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        int seed{0};
        for (const QString &suffix : MeowLibrary::suffixes()) {
            QVERIFY2(library.addData(soundBytes(++seed), QStringLiteral("meow.") + suffix),
                     qPrintable(library.problem()));
        }
        QCOMPARE(library.sounds().size(), MeowLibrary::suffixes().size());
    }

    void refusesAnEmptySound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(!library.addData(QByteArray{}, QStringLiteral("meow.wav")));
        QVERIFY(library.sounds().isEmpty());
    }

    void refusesASoundPastTheSizeLimit()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(!library.addData(QByteArray(MeowLibrary::maximumSoundBytes + 1, 'x'),
                                 QStringLiteral("long.wav")));
        QVERIFY(library.sounds().isEmpty());

        QVERIFY(library.addData(QByteArray(MeowLibrary::maximumSoundBytes, 'x'),
                                QStringLiteral("long.wav")));
        QCOMPARE(library.sounds().size(), 1);
    }

    void refusesACopyOfAStoredSound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(library.addData(soundBytes(1), QStringLiteral("meow.wav")));
        QVERIFY(!library.addData(soundBytes(1), QStringLiteral("again.wav")));
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("meow.wav")});

        // Same length, other bytes: a different sound.
        QVERIFY(library.addData(soundBytes(2), QStringLiteral("again.wav")));
        QCOMPARE(library.sounds().size(), 2);
    }

    void refusesASoundPastTheCountLimit()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        for (int index{0}; index < MeowLibrary::maximumSounds; ++index) {
            QVERIFY2(library.addData(soundBytes(index), QStringLiteral("meow.wav")),
                     qPrintable(library.problem()));
        }
        QVERIFY(!library.addData(soundBytes(-1), QStringLiteral("meow.wav")));
        QCOMPARE(library.sounds().size(), MeowLibrary::maximumSounds);
    }

    void clearsTheProblemOnTheNextSuccess()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(!library.addData(soundBytes(1), QStringLiteral("meow.txt")));
        QVERIFY(!library.problem().isEmpty());
        QVERIFY(library.addData(soundBytes(1), QStringLiteral("meow.wav")));
        QVERIFY(library.problem().isEmpty());
    }

    void addsALocalFile()
    {
        QTemporaryDir source;
        QTemporaryDir directory;
        QVERIFY(source.isValid() && directory.isValid());
        const QString path{source.filePath(QStringLiteral("Purr.ogg"))};
        writeFile(path, soundBytes(7));
        MeowLibrary library{directory.path()};

        QVERIFY(library.addFile(QUrl::fromLocalFile(path)));

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("purr.ogg")});
        QVERIFY(QFileInfo::exists(path));
    }

    void refusesAMissingFile()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(
            !library.addFile(QUrl::fromLocalFile(directory.filePath(QStringLiteral("gone.wav")))));
        QVERIFY(!library.addFile(QUrl{QStringLiteral("https://example.org/meow.wav")}));
        QVERIFY(library.sounds().isEmpty());
    }

    void addFilesKeepsEveryRefusal()
    {
        QTemporaryDir source;
        QTemporaryDir directory;
        QVERIFY(source.isValid() && directory.isValid());
        const QString good{source.filePath(QStringLiteral("good.wav"))};
        const QString text{source.filePath(QStringLiteral("notes.txt"))};
        const QString copy{source.filePath(QStringLiteral("copy.wav"))};
        writeFile(good, soundBytes(1));
        writeFile(text, soundBytes(2));
        writeFile(copy, soundBytes(1));
        MeowLibrary library{directory.path()};

        // The refusals come first and last, so a success in between cannot
        // leave the first one unreported.
        const int added{library.addFiles(
            {QUrl::fromLocalFile(text), QUrl::fromLocalFile(good), QUrl::fromLocalFile(copy)})};

        QCOMPARE(added, 1);
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("good.wav")});
        QVERIFY(library.problem().contains(QStringLiteral("notes.txt")));
        QVERIFY(library.problem().contains(QStringLiteral("copy.wav")));
    }

    void addFilesClearsTheProblemWhenAllAreAdded()
    {
        QTemporaryDir source;
        QTemporaryDir directory;
        QVERIFY(source.isValid() && directory.isValid());
        const QString first{source.filePath(QStringLiteral("first.wav"))};
        const QString second{source.filePath(QStringLiteral("second.mp3"))};
        writeFile(first, soundBytes(1));
        writeFile(second, soundBytes(2));
        MeowLibrary library{directory.path()};
        QVERIFY(!library.addData(soundBytes(3), QStringLiteral("meow.txt")));

        QCOMPARE(library.addFiles({QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)}), 2);
        QVERIFY(library.problem().isEmpty());
        QCOMPARE(library.sounds().size(), 2);
    }

    void removesAListedSound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addData(soundBytes(1), QStringLiteral("one.wav")));
        QVERIFY(library.addData(soundBytes(2), QStringLiteral("two.wav")));
        const QUrl first{urlOf(library, 0)};
        QSignalSpy changed{&library, &MeowLibrary::soundsChanged};

        QVERIFY(library.remove(first));

        QCOMPARE(changed.count(), 1);
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("two.wav")});
        QVERIFY(!QFileInfo::exists(first.toLocalFile()));
    }

    void refusesToRemoveAFileItDoesNotList()
    {
        QTemporaryDir outside;
        QTemporaryDir directory;
        QVERIFY(outside.isValid() && directory.isValid());
        const QString stranger{outside.filePath(QStringLiteral("keep.wav"))};
        writeFile(stranger, soundBytes(1));
        const QString note{directory.filePath(QStringLiteral("notes.txt"))};
        writeFile(note, soundBytes(2));
        MeowLibrary library{directory.path()};
        QVERIFY(library.addData(soundBytes(3), QStringLiteral("meow.wav")));

        QVERIFY(!library.remove(QUrl::fromLocalFile(stranger)));
        QVERIFY(!library.remove(QUrl::fromLocalFile(note)));
        QVERIFY(!library.remove(
            QUrl::fromLocalFile(directory.filePath(QStringLiteral("../meow.wav")))));
        QVERIFY(!library.remove(QUrl{}));

        QVERIFY(QFileInfo::exists(stranger));
        QVERIFY(QFileInfo::exists(note));
        QCOMPARE(library.sounds().size(), 1);
    }

    void playsEverySoundOnceARound_data()
    {
        QTest::addColumn<int>("count");
        QTest::newRow("two") << 2;
        QTest::newRow("three") << 3;
        QTest::newRow("five") << 5;
    }

    void playsEverySoundOnceARound()
    {
        QFETCH(int, count);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        for (int index{0}; index < count; ++index) {
            QVERIFY(library.addData(soundBytes(index), QStringLiteral("meow.wav")));
        }
        QSet<QUrl> listed;
        for (int index{0}; index < count; ++index) {
            listed.insert(urlOf(library, index));
        }

        QUrl previous;
        QSet<QList<QUrl>> orders;
        for (int round{0}; round < 200; ++round) {
            QList<QUrl> order;
            for (int index{0}; index < count; ++index) {
                const QUrl sound{library.pick()};
                QVERIFY2(listed.contains(sound), qPrintable(sound.toString()));
                QVERIFY2(sound != previous, qPrintable(sound.toString()));
                previous = sound;
                order.append(sound);
            }
            QCOMPARE((QSet<QUrl>{order.cbegin(), order.cend()}), listed);
            orders.insert(order);
        }

        // Two sounds can only alternate. Past that, a round may start with any
        // sound but the one before it, so 200 rounds all in the same order
        // have a chance of (1/2)^199 at most.
        QCOMPARE(orders.size() > 1, count > 2);
    }

    void playsALoneSoundEveryTime()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addData(soundBytes(0), QStringLiteral("meow.wav")));

        for (int round{0}; round < 5; ++round) {
            QCOMPARE(library.pick(), urlOf(library, 0));
        }
    }

    void addsANewSoundToTheCurrentRound()
    {
        // A round that left the new sound out could still play it next by
        // chance, so the check runs on several libraries.
        for (int trial{0}; trial < 20; ++trial) {
            QTemporaryDir directory;
            QVERIFY(directory.isValid());
            MeowLibrary library{directory.path()};
            for (int index{0}; index < 3; ++index) {
                QVERIFY(library.addData(soundBytes(index), QStringLiteral("meow.wav")));
            }
            const QUrl first{library.pick()};
            QVERIFY(library.addData(soundBytes(3), QStringLiteral("late.wav")));

            QSet<QUrl> rest;
            for (int index{0}; index < 3; ++index) {
                rest.insert(library.pick());
            }
            QSet<QUrl> expected;
            for (int index{0}; index < 4; ++index) {
                expected.insert(urlOf(library, index));
            }
            expected.remove(first);
            QCOMPARE(rest, expected);
        }
    }

    void dropsADeletedSoundFromTheCurrentRound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        for (int index{0}; index < 3; ++index) {
            QVERIFY(library.addData(soundBytes(index), QStringLiteral("meow.wav")));
        }
        const QUrl first{library.pick()};
        QList<QUrl> others;
        for (int index{0}; index < 3; ++index) {
            if (urlOf(library, index) != first) {
                others.append(urlOf(library, index));
            }
        }
        QVERIFY(library.remove(others.at(0)));

        // The round has only the other sound left. The next round holds the
        // first and that one, and cannot start with the one just played.
        QCOMPARE(library.pick(), others.at(1));
        QCOMPARE(library.pick(), first);
        QCOMPARE(library.pick(), others.at(1));
    }

    void listsSoundsPutThereByHand()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        writeFile(directory.filePath(QStringLiteral("Loud.MP3")), soundBytes(1));
        writeFile(directory.filePath(QStringLiteral("readme.txt")), soundBytes(2));
        QVERIFY(QDir{directory.path()}.mkdir(QStringLiteral("nested.wav")));

        const MeowLibrary library{directory.path()};

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("Loud.MP3")});
    }

    void refusesWritesWithoutADirectory()
    {
        MeowLibrary library{QString{}};

        QVERIFY(!library.isReady());
        QVERIFY(!library.addData(soundBytes(1), QStringLiteral("meow.wav")));
        QVERIFY(library.sounds().isEmpty());
        QVERIFY(library.pick().isEmpty());
    }

    void readsAJsonListing()
    {
        const QStringList names{MeowLibrary::namesInListing(
            QByteArrayLiteral("[\"Meow.wav\", 3, \"purr.mp3\", \"../escape.wav\"]"))};

        QCOMPARE(names,
                 (QStringList{QStringLiteral("Meow.wav"),
                              QStringLiteral("purr.mp3"),
                              QStringLiteral("../escape.wav")}));
    }

    void readsAGeneratedFolderPage()
    {
        // The shapes Apache, nginx and Python's http.server write.
        const QByteArray page{
            QByteArrayLiteral("<html><body><h1>Index of /Kerfur/assets/sounds</h1>"
                              "<a href=\"?C=N;O=D\">Name</a>"
                              "<a href=\"/Kerfur/\">Parent Directory</a>"
                              "<a href=\"../\">../</a>"
                              "<a href=\"Big%20Meow.wav\">Big Meow.wav</a>"
                              "<a HREF='purr.mp3'>purr.mp3</a>"
                              "<a href=\"tom&amp;jerry.ogg\">tom&amp;jerry.ogg</a>"
                              "<a href=\"sub/\">sub/</a>"
                              "</body></html>")};

        const QStringList names{MeowLibrary::namesInListing(page)};

        QVERIFY(names.contains(QStringLiteral("Big Meow.wav")));
        QVERIFY(names.contains(QStringLiteral("purr.mp3")));
        QVERIFY(names.contains(QStringLiteral("tom&jerry.ogg")));
        QStringList sounds;
        for (const QString &name : names) {
            if (MeowLibrary::isPlainSoundName(name)) {
                sounds.append(name);
            }
        }
        QCOMPARE(sounds,
                 (QStringList{QStringLiteral("Big Meow.wav"),
                              QStringLiteral("purr.mp3"),
                              QStringLiteral("tom&jerry.ogg")}));
    }

    void readsNothingFromAnEmptyListing()
    {
        QVERIFY(MeowLibrary::namesInListing(QByteArray{}).isEmpty());
        QVERIFY(MeowLibrary::namesInListing(QByteArrayLiteral("{\"names\": []}")).isEmpty());
    }

    void takesOnlyPlainSoundNames()
    {
        QVERIFY(MeowLibrary::isPlainSoundName(QStringLiteral("Meow (1).WAV")));
        QVERIFY(MeowLibrary::isPlainSoundName(QStringLiteral("purr.m4a")));

        QVERIFY(!MeowLibrary::isPlainSoundName(QString{}));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral("../meow.wav")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral("sub/meow.wav")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral("sub\\meow.wav")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral("https:meow.wav")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral(".meow.wav")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral("meow\n.wav")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QStringLiteral("meow.txt")));
        QVERIFY(!MeowLibrary::isPlainSoundName(QString(300, QLatin1Char('a')) +
                                               QStringLiteral(".wav")));
    }

    void takesOnlyDefaultNames()
    {
        QVERIFY(MeowLibrary::isDefaultMeowName(QStringLiteral("meow_0.mp3")));
        QVERIFY(MeowLibrary::isDefaultMeowName(QStringLiteral("meow_12.WAV")));
        QVERIFY(MeowLibrary::isDefaultAngryName(QStringLiteral("angry.flac")));

        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("meow_.wav")));
        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("meow_x.wav")));
        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("meow-1.wav")));
        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("Meow_1.wav")));
        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("meow_1.2.wav")));
        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("meow_1.txt")));
        QVERIFY(!MeowLibrary::isDefaultMeowName(QStringLiteral("angry.wav")));
        QVERIFY(!MeowLibrary::isDefaultAngryName(QStringLiteral("angry_1.wav")));
        QVERIFY(!MeowLibrary::isDefaultAngryName(QStringLiteral("angry.txt")));
        QVERIFY(!MeowLibrary::isDefaultAngryName(QStringLiteral("angry")));
        QVERIFY(!MeowLibrary::isDefaultAngryName(QStringLiteral("meow_0.wav")));
    }

    void offersEachDefaultOnce()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        const QStringList listed{QStringLiteral("meow_10.wav"),
                                 QStringLiteral("../meow_3.wav"),
                                 QStringLiteral("notes.txt"),
                                 QStringLiteral("angry.ogg"),
                                 QStringLiteral("meow_10.wav"),
                                 QStringLiteral("purr.mp3"),
                                 QStringLiteral("angry.wav"),
                                 QStringLiteral("meow_2.mp3")};

        QCOMPARE(library.defaultsToOffer(listed),
                 (QStringList{QStringLiteral("meow_2.mp3"),
                              QStringLiteral("meow_10.wav"),
                              QStringLiteral("angry.ogg")}));

        QVERIFY(library.addDefault(QStringLiteral("meow_10.wav"), soundBytes(1)));
        QCOMPARE(library.defaultsToOffer(listed),
                 (QStringList{QStringLiteral("meow_2.mp3"), QStringLiteral("angry.ogg")}));
        QVERIFY(!library.addDefault(QStringLiteral("meow_10.wav"), soundBytes(2)));
        QVERIFY(!library.addDefault(QStringLiteral("purr.mp3"), soundBytes(3)));
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("meow-10.wav")});
    }

    void offersAtMostTheSoundLimit()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const MeowLibrary library{directory.path()};
        QStringList listed{QStringLiteral("angry.wav")};
        for (qsizetype index{MeowLibrary::maximumSounds + 4}; index >= 0; --index) {
            listed.append(QStringLiteral("meow_%1.wav").arg(index));
        }

        const QStringList offered{library.defaultsToOffer(listed)};

        // The lowest numbers, and the angry sound on top of the limit.
        QCOMPARE(offered.size(), MeowLibrary::maximumSounds + 1);
        QCOMPARE(offered.first(), QStringLiteral("meow_0.wav"));
        QCOMPARE(offered.at(MeowLibrary::maximumSounds - 1),
                 QStringLiteral("meow_%1.wav").arg(MeowLibrary::maximumSounds - 1));
        QCOMPARE(offered.last(), QStringLiteral("angry.wav"));
    }

    void marksAKeptDefault()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};

        QVERIFY(library.addData(soundBytes(1), QStringLiteral("mine.wav")));
        QVERIFY(library.addDefault(QStringLiteral("meow_7.wav"), soundBytes(2)));

        QCOMPARE(namesOf(library),
                 (QStringList{QStringLiteral("meow-7.wav"), QStringLiteral("mine.wav")}));
        QCOMPARE(defaultNamesOf(library), QStringList{QStringLiteral("meow-7.wav")});
        QCOMPARE(library.removedDefaults(), 0);
        QVERIFY(library.problem().isEmpty());
    }

    void remembersARefusedDefaultQuietly()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addData(soundBytes(1), QStringLiteral("mine.wav")));

        QVERIFY(!library.addDefault(QStringLiteral("meow_3.wav"), soundBytes(1)));

        QVERIFY(library.problem().isEmpty());
        QVERIFY(library.defaultsToOffer({QStringLiteral("meow_3.wav")}).isEmpty());
        QCOMPARE(library.removedDefaults(), 0);
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("mine.wav")});
    }

    void remembersADeletedDefaultAcrossARestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            MeowLibrary library{directory.path()};
            QVERIFY(library.addDefault(QStringLiteral("meow_0.wav"), soundBytes(1)));
            QVERIFY(library.addDefault(QStringLiteral("meow_1.wav"), soundBytes(2)));
            QVERIFY(library.addData(soundBytes(3), QStringLiteral("mine.wav")));

            QVERIFY(library.remove(urlNamed(library, QStringLiteral("meow-0.wav"))));
            QCOMPARE(library.removedDefaults(), 1);
        }

        const MeowLibrary reopened{directory.path()};
        QCOMPARE(namesOf(reopened),
                 (QStringList{QStringLiteral("meow-1.wav"), QStringLiteral("mine.wav")}));
        QCOMPARE(defaultNamesOf(reopened), QStringList{QStringLiteral("meow-1.wav")});
        QCOMPARE(reopened.removedDefaults(), 1);
        QVERIFY(
            reopened.defaultsToOffer({QStringLiteral("meow_0.wav"), QStringLiteral("meow_1.wav")})
                .isEmpty());
    }

    void keepsAnOwnSoundApartFromADeletedDefault()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addDefault(QStringLiteral("meow_0.wav"), soundBytes(1)));
        QVERIFY(library.remove(urlNamed(library, QStringLiteral("meow-0.wav"))));

        QVERIFY(library.addData(soundBytes(2), QStringLiteral("meow-0.wav")));

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("meow-0.wav")});
        QVERIFY(defaultNamesOf(library).isEmpty());
        QCOMPARE(library.removedDefaults(), 1);
    }

    void countsADefaultDeletedByHand()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            MeowLibrary library{directory.path()};
            QVERIFY(library.addDefault(QStringLiteral("meow_0.wav"), soundBytes(1)));
        }
        QVERIFY(QFile::remove(directory.filePath(QStringLiteral("meow-0.wav"))));

        const MeowLibrary reopened{directory.path()};

        QCOMPARE(reopened.removedDefaults(), 1);
        QVERIFY(reopened.defaultsToOffer({QStringLiteral("meow_0.wav")}).isEmpty());
    }

    void restoresDeletedAndRefusedDefaults()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addData(soundBytes(9), QStringLiteral("mine.wav")));
        QVERIFY(library.addDefault(QStringLiteral("meow_0.wav"), soundBytes(1)));
        QVERIFY(library.addDefault(QStringLiteral("meow_1.wav"), soundBytes(2)));
        QVERIFY(!library.addDefault(QStringLiteral("meow_2.wav"), soundBytes(9)));
        QVERIFY(library.remove(urlNamed(library, QStringLiteral("meow-0.wav"))));
        const QStringList listed{QStringLiteral("meow_0.wav"),
                                 QStringLiteral("meow_1.wav"),
                                 QStringLiteral("meow_2.wav")};
        QVERIFY(library.defaultsToOffer(listed).isEmpty());

        library.restoreDefaults();

        QCOMPARE(library.removedDefaults(), 0);
        QCOMPARE(library.defaultsToOffer(listed),
                 (QStringList{QStringLiteral("meow_0.wav"), QStringLiteral("meow_2.wav")}));
        QVERIFY(library.addDefault(QStringLiteral("meow_0.wav"), soundBytes(1)));
        QCOMPARE(defaultNamesOf(library),
                 (QStringList{QStringLiteral("meow-0.wav"), QStringLiteral("meow-1.wav")}));

        // The record on disk says the same after a restart.
        const MeowLibrary reopened{directory.path()};
        QCOMPARE(reopened.defaultsToOffer(listed), QStringList{QStringLiteral("meow_2.wav")});
    }

    void ignoresTheRecordAsASound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addDefault(QStringLiteral("meow_0.wav"), soundBytes(1)));

        QVERIFY(QFileInfo::exists(directory.filePath(MeowLibrary::defaultsRecordName())));
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("meow-0.wav")});
    }

    void takesTheDefaultAngrySound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QSignalSpy changed{&library, &MeowLibrary::angrySoundChanged};

        QVERIFY(library.addDefault(QStringLiteral("angry.wav"), soundBytes(1)));

        QCOMPARE(changed.count(), 1);
        QCOMPARE(library.angrySound(),
                 QUrl::fromLocalFile(directory.filePath(QStringLiteral("angry/angry.wav"))));
        QVERIFY(library.angrySoundIsDefault());
        QVERIFY(library.sounds().isEmpty());
        QCOMPARE(library.removedDefaults(), 0);
        // One angry default, whatever else the folder lists.
        QVERIFY(library.defaultsToOffer({QStringLiteral("angry.mp3")}).isEmpty());
        QVERIFY(!library.addDefault(QStringLiteral("angry.mp3"), soundBytes(2)));
        QVERIFY(library.angrySoundIsDefault());

        const MeowLibrary reopened{directory.path()};
        QVERIFY(reopened.angrySoundIsDefault());
    }

    void keepsAChosenAngrySoundOverTheDefault()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.setAngryData(soundBytes(1), QStringLiteral("hiss.wav")));

        QVERIFY(!library.addDefault(QStringLiteral("angry.wav"), soundBytes(2)));

        QVERIFY(library.problem().isEmpty());
        QCOMPARE(library.angrySound(),
                 QUrl::fromLocalFile(directory.filePath(QStringLiteral("angry/hiss.wav"))));
        QVERIFY(!library.angrySoundIsDefault());
        QVERIFY(library.defaultsToOffer({QStringLiteral("angry.wav")}).isEmpty());
        QCOMPARE(library.removedDefaults(), 0);
    }

    void remembersADeletedAngryDefault()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            MeowLibrary library{directory.path()};
            QVERIFY(library.addDefault(QStringLiteral("angry.wav"), soundBytes(1)));

            QVERIFY(library.removeAngrySound());

            QVERIFY(library.angrySound().isEmpty());
            QVERIFY(!library.angrySoundIsDefault());
            QCOMPARE(library.removedDefaults(), 1);
        }

        MeowLibrary reopened{directory.path()};
        QCOMPARE(reopened.removedDefaults(), 1);
        QVERIFY(reopened.defaultsToOffer({QStringLiteral("angry.wav")}).isEmpty());

        reopened.restoreDefaults();

        QCOMPARE(reopened.removedDefaults(), 0);
        QCOMPARE(reopened.defaultsToOffer({QStringLiteral("angry.wav")}),
                 QStringList{QStringLiteral("angry.wav")});
        QVERIFY(reopened.addDefault(QStringLiteral("angry.wav"), soundBytes(1)));
        QVERIFY(reopened.angrySoundIsDefault());
    }

    void replacingTheAngryDefaultLeavesItUndeleted()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addDefault(QStringLiteral("angry.wav"), soundBytes(1)));
        QSignalSpy changed{&library, &MeowLibrary::angrySoundChanged};

        // The same file name, so only the default flag tells them apart.
        QVERIFY(library.setAngryData(soundBytes(2), QStringLiteral("angry.wav")));

        QCOMPARE(changed.count(), 1);
        QVERIFY(!library.angrySoundIsDefault());
        QCOMPARE(library.removedDefaults(), 0);
        QVERIFY(library.defaultsToOffer({QStringLiteral("angry.wav")}).isEmpty());
    }

    void keepsTheAngrySoundApartFromTheMeows()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QSignalSpy changed{&library, &MeowLibrary::angrySoundChanged};

        QVERIFY(library.angrySound().isEmpty());
        QVERIFY(library.setAngryData(soundBytes(1), QStringLiteral("Hiss!.WAV")));

        QCOMPARE(changed.count(), 1);
        const QString stored{directory.filePath(QStringLiteral("angry/hiss.wav"))};
        QCOMPARE(library.angrySound(), QUrl::fromLocalFile(stored));
        QVERIFY(library.sounds().isEmpty());
        QVERIFY(library.pick().isEmpty());

        // Read back from the directory after a restart.
        const MeowLibrary reopened{directory.path()};
        QCOMPARE(reopened.angrySound(), QUrl::fromLocalFile(stored));
    }

    void replacesTheAngrySound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.setAngryData(soundBytes(1), QStringLiteral("hiss.wav")));

        QVERIFY(library.setAngryData(soundBytes(2), QStringLiteral("growl.mp3")));

        QCOMPARE(library.angrySound(),
                 QUrl::fromLocalFile(directory.filePath(QStringLiteral("angry/growl.mp3"))));
        QCOMPARE(QDir{directory.filePath(QStringLiteral("angry"))}.entryList(QDir::Files),
                 QStringList{QStringLiteral("growl.mp3")});
    }

    void refusesAnAngrySoundItCannotPlay()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.setAngryData(soundBytes(1), QStringLiteral("hiss.wav")));

        QVERIFY(!library.setAngryData(soundBytes(2), QStringLiteral("notes.txt")));
        QVERIFY(!library.setAngryData(QByteArray{}, QStringLiteral("empty.wav")));

        QVERIFY(!library.problem().isEmpty());
        QCOMPARE(library.angrySound(),
                 QUrl::fromLocalFile(directory.filePath(QStringLiteral("angry/hiss.wav"))));
    }

    void removesTheAngrySound()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MeowLibrary library{directory.path()};
        QVERIFY(library.addData(soundBytes(1), QStringLiteral("meow.wav")));
        QVERIFY(library.setAngryData(soundBytes(2), QStringLiteral("hiss.wav")));

        QVERIFY(library.removeAngrySound());

        QVERIFY(library.angrySound().isEmpty());
        QVERIFY(!QFileInfo::exists(directory.filePath(QStringLiteral("angry/hiss.wav"))));
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("meow.wav")});
        QVERIFY(library.removeAngrySound());
    }

    void refusesAnAngrySoundWithoutADirectory()
    {
        MeowLibrary library{QString{}};

        QVERIFY(!library.setAngryData(soundBytes(1), QStringLiteral("hiss.wav")));
        QVERIFY(library.angrySound().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestMeowLibrary)
#include "tst_meowlibrary.moc"
