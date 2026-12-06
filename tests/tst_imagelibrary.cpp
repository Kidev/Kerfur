// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "imagelibrary.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantMap>

using namespace Kerfur;

namespace {

/// A PNG `size` pixels large, filled with a colour `seed` picks, so that two
/// seeds below 65536 never give the same bytes.
QByteArray pngBytes(int seed, QSize size = QSize{2, 2})
{
    QImage image{size, QImage::Format_RGB32};
    image.fill(qRgb(seed % 256, (seed / 256) % 256, 7));
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return buffer.data();
}

void writeFile(const QString &path, const QByteArray &contents)
{
    QDir{}.mkpath(QFileInfo{path}.absolutePath());
    QFile file{path};
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
    QCOMPARE(file.write(contents), static_cast<qint64>(contents.size()));
}

QStringList namesOf(const ImageLibrary &library)
{
    QStringList names;
    for (const QVariant &image : library.images()) {
        names.append(image.toMap().value(QStringLiteral("name")).toString());
    }
    return names;
}

QStringList defaultNamesOf(const ImageLibrary &library)
{
    QStringList names;
    for (const QVariant &image : library.images()) {
        const QVariantMap map{image.toMap()};
        if (map.value(QStringLiteral("isDefault")).toBool()) {
            names.append(map.value(QStringLiteral("name")).toString());
        }
    }
    return names;
}

QUrl urlNamed(const ImageLibrary &library, const QString &name)
{
    for (const QVariant &image : library.images()) {
        const QVariantMap map{image.toMap()};
        if (map.value(QStringLiteral("name")).toString() == name) {
            return QUrl{map.value(QStringLiteral("url")).toString()};
        }
    }
    return {};
}

} // namespace

class TestImageLibrary : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Test mode moves the application data location under ~/.qttest, so
        // the images of a real installation are never touched.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("kidev"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_imagelibrary"));
    }

    void startsEmptyAndShowsNothing()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        ImageLibrary library{directory.path()};

        QVERIFY(library.isReady());
        QVERIFY(library.images().isEmpty());
        QVERIFY(library.pick().isEmpty());
        QVERIFY(!library.showRandom());
        QVERIFY(library.shown().isEmpty());
        QVERIFY(library.problem().isEmpty());
    }

    void writableDirectoryIsUnderApplicationData()
    {
        const QString appData{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)};
        QCOMPARE(ImageLibrary::writableDirectory(), QDir::cleanPath(appData + QStringLiteral("/images")));
    }

    void addsAnImageUnderACleanName()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QSignalSpy changed{&library, &ImageLibrary::imagesChanged};

        QVERIFY(library.addData(pngBytes(1), QStringLiteral("Staring Cat.PNG")));

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("staring-cat.png")});
        QCOMPARE(changed.count(), 1);
        QVERIFY(QFile::exists(directory.filePath(QStringLiteral("staring-cat.png"))));
    }

    void numbersASecondImageOfTheSameName()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(library.addData(pngBytes(1), QStringLiteral("cat.png")));
        QVERIFY(library.addData(pngBytes(2), QStringLiteral("cat.png")));

        QCOMPARE(namesOf(library), (QStringList{QStringLiteral("cat-2.png"), QStringLiteral("cat.png")}));
    }

    void refusesAnUnknownSuffix()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(!library.addData(pngBytes(1), QStringLiteral("cat.txt")));
        QVERIFY(library.images().isEmpty());
        QVERIFY(!library.problem().isEmpty());
    }

    void refusesBytesThatAreNoImage()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(!library.addData(QByteArrayLiteral("not a picture at all"), QStringLiteral("cat.png")));
        QVERIFY(library.images().isEmpty());
        QVERIFY(!library.problem().isEmpty());

        QVERIFY(library.addData(pngBytes(1), QStringLiteral("cat.png")));
        QCOMPARE(library.images().size(), 1);
    }

    void refusesAnEmptyImage()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(!library.addData(QByteArray{}, QStringLiteral("cat.png")));
        QVERIFY(library.images().isEmpty());
    }

    void refusesAnImagePastTheSideLimit()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        const int side{ImageLibrary::maximumImageSide};

        QVERIFY(!library.addData(pngBytes(1, QSize{side + 1, 1}), QStringLiteral("wide.png")));
        QVERIFY(!library.addData(pngBytes(2, QSize{1, side + 1}), QStringLiteral("tall.png")));
        QVERIFY(library.images().isEmpty());

        QVERIFY(library.addData(pngBytes(3, QSize{side, 1}), QStringLiteral("widest.png")));
        QCOMPARE(library.images().size(), 1);
    }

    void refusesACopyOfAStoredImage()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(library.addData(pngBytes(1), QStringLiteral("cat.png")));
        QVERIFY(!library.addData(pngBytes(1), QStringLiteral("again.png")));
        QCOMPARE(library.images().size(), 1);
    }

    void refusesAnImagePastTheCountLimit()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        for (int seed{0}; seed < ImageLibrary::maximumImages; ++seed) {
            QVERIFY(library.addData(pngBytes(seed), QStringLiteral("cat.png")));
        }

        QVERIFY(!library.addData(pngBytes(1000), QStringLiteral("cat.png")));
        QCOMPARE(library.images().size(), ImageLibrary::maximumImages);
    }

    void addsALocalFile()
    {
        QTemporaryDir source;
        QTemporaryDir directory;
        const QString path{source.filePath(QStringLiteral("cat.bmp"))};
        QImage image{QSize{4, 4}, QImage::Format_RGB32};
        image.fill(qRgb(10, 20, 30));
        QVERIFY(image.save(path, "BMP"));
        ImageLibrary library{directory.path()};

        QVERIFY(library.addFile(QUrl::fromLocalFile(path)));
        QCOMPARE(namesOf(library), QStringList{QStringLiteral("cat.bmp")});
    }

    void refusesAMissingFile()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(!library.addFile(QUrl::fromLocalFile(directory.filePath(QStringLiteral("gone.png")))));
        QVERIFY(!library.problem().isEmpty());
    }

    void removesAListedImageAndStopsShowingIt()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addData(pngBytes(1), QStringLiteral("cat.png")));
        const QUrl image{urlNamed(library, QStringLiteral("cat.png"))};
        QVERIFY(library.show(image));
        QCOMPARE(library.shown(), image);
        QSignalSpy shownChanged{&library, &ImageLibrary::shownChanged};

        QVERIFY(library.remove(image));

        QVERIFY(library.images().isEmpty());
        QVERIFY(library.shown().isEmpty());
        QCOMPARE(shownChanged.count(), 1);
        QVERIFY(!QFile::exists(image.toLocalFile()));
    }

    void refusesToRemoveAFileItDoesNotList()
    {
        QTemporaryDir directory;
        QTemporaryDir elsewhere;
        const QString outside{elsewhere.filePath(QStringLiteral("cat.png"))};
        writeFile(outside, pngBytes(1));
        ImageLibrary library{directory.path()};

        QVERIFY(!library.remove(QUrl::fromLocalFile(outside)));
        QVERIFY(QFile::exists(outside));
        QVERIFY(!library.remove(QUrl::fromLocalFile(directory.filePath(QStringLiteral("../cat.png")))));
    }

    void showsOnlyAListedImage()
    {
        QTemporaryDir directory;
        QTemporaryDir elsewhere;
        const QString outside{elsewhere.filePath(QStringLiteral("cat.png"))};
        writeFile(outside, pngBytes(1));
        ImageLibrary library{directory.path()};
        QVERIFY(library.addData(pngBytes(2), QStringLiteral("listed.png")));

        QVERIFY(!library.show(QUrl::fromLocalFile(outside)));
        QVERIFY(library.shown().isEmpty());

        const QUrl listed{urlNamed(library, QStringLiteral("listed.png"))};
        QVERIFY(library.show(listed));
        QCOMPARE(library.shown(), listed);
    }

    void hidesTheShownImage()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addData(pngBytes(1), QStringLiteral("cat.png")));
        QVERIFY(library.showRandom());
        QVERIFY(!library.shown().isEmpty());

        library.hide();

        QVERIFY(library.shown().isEmpty());
    }

    void neverPicksTheSameImageTwiceInARow()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addData(pngBytes(1), QStringLiteral("one.png")));
        QVERIFY(library.addData(pngBytes(2), QStringLiteral("two.png")));

        QUrl previous{library.pick()};
        for (int round{0}; round < 50; ++round) {
            const QUrl next{library.pick()};
            QVERIFY(next != previous);
            previous = next;
        }
    }

    void picksALoneImageEveryTime()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addData(pngBytes(1), QStringLiteral("one.png")));
        const QUrl only{urlNamed(library, QStringLiteral("one.png"))};

        QCOMPARE(library.pick(), only);
        QCOMPARE(library.pick(), only);
    }

    void listsImagesPutThereByHand()
    {
        QTemporaryDir directory;
        writeFile(directory.filePath(QStringLiteral("by-hand.png")), pngBytes(1));
        writeFile(directory.filePath(QStringLiteral("notes.txt")), QByteArrayLiteral("text"));

        ImageLibrary library{directory.path()};

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("by-hand.png")});
    }

    void refusesWritesWithoutADirectory()
    {
        ImageLibrary library{QString{}};

        QVERIFY(!library.isReady());
        QVERIFY(!library.addData(pngBytes(1), QStringLiteral("cat.png")));
        QVERIFY(library.images().isEmpty());
    }

    void takesOnlyPlainImageNames()
    {
        QVERIFY(ImageLibrary::isPlainImageName(QStringLiteral("Stare (1).JPG")));
        QVERIFY(ImageLibrary::isPlainImageName(QStringLiteral("stare.webp")));

        QVERIFY(!ImageLibrary::isPlainImageName(QStringLiteral("index.json")));
        QVERIFY(!ImageLibrary::isPlainImageName(QStringLiteral("../stare.png")));
        QVERIFY(!ImageLibrary::isPlainImageName(QStringLiteral("sub/stare.png")));
        QVERIFY(!ImageLibrary::isPlainImageName(QStringLiteral(".stare.png")));
        QVERIFY(!ImageLibrary::isPlainImageName(QStringLiteral("stare.svg")));
    }

    void offersEachDefaultOnce()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        const QStringList listed{QStringLiteral("index.json"),
                                 QStringLiteral("b.png"),
                                 QStringLiteral("a.jpg"),
                                 QStringLiteral("b.png"),
                                 QStringLiteral("../c.png")};

        QCOMPARE(library.defaultsToOffer(listed), (QStringList{QStringLiteral("b.png"), QStringLiteral("a.jpg")}));

        QVERIFY(library.addDefault(QStringLiteral("b.png"), pngBytes(1)));
        QCOMPARE(library.defaultsToOffer(listed), QStringList{QStringLiteral("a.jpg")});
        QVERIFY(!library.addDefault(QStringLiteral("b.png"), pngBytes(2)));
    }

    void offersAtMostTheImageLimit()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QStringList listed;
        for (int index{0}; index < ImageLibrary::maximumImages + 5; ++index) {
            listed.append(QStringLiteral("image_%1.png").arg(index));
        }

        QCOMPARE(library.defaultsToOffer(listed).size(), ImageLibrary::maximumImages);
    }

    void marksAKeptDefault()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addData(pngBytes(1), QStringLiteral("own.png")));

        QVERIFY(library.addDefault(QStringLiteral("Stare.png"), pngBytes(2)));

        QCOMPARE(defaultNamesOf(library), QStringList{QStringLiteral("stare.png")});
        QVERIFY(QFile::exists(directory.filePath(ImageLibrary::defaultsRecordName())));
    }

    void remembersARefusedDefaultQuietly()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};

        QVERIFY(!library.addDefault(QStringLiteral("broken.png"), QByteArrayLiteral("no image")));

        QVERIFY(library.problem().isEmpty());
        QVERIFY(library.defaultsToOffer({QStringLiteral("broken.png")}).isEmpty());
    }

    void remembersADeletedDefaultAcrossARestart()
    {
        QTemporaryDir directory;
        {
            ImageLibrary library{directory.path()};
            QVERIFY(library.addDefault(QStringLiteral("stare.png"), pngBytes(1)));
            QVERIFY(library.remove(urlNamed(library, QStringLiteral("stare.png"))));
            QCOMPARE(library.removedDefaults(), 1);
        }

        ImageLibrary library{directory.path()};

        QVERIFY(library.images().isEmpty());
        QCOMPARE(library.removedDefaults(), 1);
        QVERIFY(library.defaultsToOffer({QStringLiteral("stare.png")}).isEmpty());
    }

    void countsADefaultDeletedByHand()
    {
        QTemporaryDir directory;
        {
            ImageLibrary library{directory.path()};
            QVERIFY(library.addDefault(QStringLiteral("stare.png"), pngBytes(1)));
        }
        QVERIFY(QFile::remove(directory.filePath(QStringLiteral("stare.png"))));

        ImageLibrary library{directory.path()};

        QCOMPARE(library.removedDefaults(), 1);
    }

    void restoresDeletedAndRefusedDefaults()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addDefault(QStringLiteral("kept.png"), pngBytes(1)));
        QVERIFY(library.addDefault(QStringLiteral("deleted.png"), pngBytes(2)));
        QVERIFY(!library.addDefault(QStringLiteral("refused.png"), QByteArrayLiteral("no image")));
        QVERIFY(library.remove(urlNamed(library, QStringLiteral("deleted.png"))));

        library.restoreDefaults();

        QCOMPARE(library.removedDefaults(), 0);
        QCOMPARE(library.defaultsToOffer({QStringLiteral("kept.png"),
                                          QStringLiteral("deleted.png"),
                                          QStringLiteral("refused.png")}),
                 (QStringList{QStringLiteral("deleted.png"), QStringLiteral("refused.png")}));
        QCOMPARE(defaultNamesOf(library), QStringList{QStringLiteral("kept.png")});
    }

    void ignoresTheRecordAsAnImage()
    {
        QTemporaryDir directory;
        ImageLibrary library{directory.path()};
        QVERIFY(library.addDefault(QStringLiteral("stare.png"), pngBytes(1)));

        QCOMPARE(namesOf(library), QStringList{QStringLiteral("stare.png")});
    }
};

QTEST_GUILESS_MAIN(TestImageLibrary)
#include "tst_imagelibrary.moc"
