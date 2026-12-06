// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "webfolder.h"

#include <QChar>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QUrl>

#ifdef Q_OS_WASM
#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>

#include <emscripten.h>

#include <limits>
#include <utility>
#endif

namespace Kerfur {

namespace {

/// The character references a server writes into a link: the five XML ones
/// and the apostrophe in both numeric forms.
QString decodeCharacterReferences(QString text)
{
    text.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    text.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    text.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    text.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    text.replace(QStringLiteral("&#x27;"), QStringLiteral("'"));
    text.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    // Last, so that `&amp;lt;` stays `&lt;`.
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return text;
}

} // namespace

QStringList namesInListing(const QByteArray &listing)
{
    QStringList names;
    QJsonParseError error{};
    const QJsonDocument document{QJsonDocument::fromJson(listing, &error)};
    if (error.error == QJsonParseError::NoError && document.isArray()) {
        // Copy initialization: a braced QJsonArray picks the initializer list
        // constructor and nests the array one level down.
        const QJsonArray listed = document.array();
        for (const QJsonValue &value : listed) {
            if (value.isString()) {
                names.append(value.toString());
            }
        }
        return names;
    }

    // A generated folder page links each file by its name, relative to the
    // folder. A query or a fragment ends the name: Apache's sort links are
    // nothing but one.
    static const QRegularExpression link{QStringLiteral("href\\s*=\\s*[\"']([^\"'?#]*)"),
                                         QRegularExpression::CaseInsensitiveOption};
    const QString page{QString::fromUtf8(listing)};
    QRegularExpressionMatchIterator matches{link.globalMatch(page)};
    while (matches.hasNext()) {
        const QString target{decodeCharacterReferences(matches.next().captured(1))};
        names.append(QUrl::fromPercentEncoding(target.toUtf8()));
    }
    return names;
}

bool isPlainFileName(const QString &name, const QStringList &suffixes)
{
    if (name.isEmpty() || name.size() > maximumFileNameLength || name.startsWith(QLatin1Char('.'))) {
        return false;
    }
    for (const QChar character : name) {
        if (character == QLatin1Char('/') || character == QLatin1Char('\\') ||
            character == QLatin1Char(':') || character.category() == QChar::Other_Control) {
            return false;
        }
    }
    return suffixes.contains(QFileInfo{name}.suffix().toLower());
}

} // namespace Kerfur

#ifdef Q_OS_WASM

namespace Kerfur {

namespace {

/// One request the browser has still to answer.
struct WebRequest
{
    QPointer<QObject> context;
    /// The most bytes the reply may hand over.
    qsizetype limit{0};
    /// The reply's bytes, between `kerfurWebTransferBuffer` and the call that
    /// reads them, which the browser makes in one go on the main thread.
    QByteArray transfer;
    /// The storage directory a mount or a persist is for.
    QString directory;
    std::function<void(const QByteArray &)> listed;
    std::function<void(WebFetch, const QByteArray &)> fetched;
};

/// Somebody waiting for a storage operation, and the answer to give them.
struct StorageCallback
{
    QPointer<QObject> context;
    std::function<void(bool)> done;
};

/// One directory mounted on IndexedDB. Its operations run one at a time: a
/// write that started before a file was deleted and finished after it would
/// otherwise store the file again.
struct StorageMount
{
    /// The mount, or a write, is in flight.
    bool busy{false};
    /// The callers of the operation in flight.
    QList<StorageCallback> running;
    /// Callers who asked for a write while one was in flight. One more write
    /// runs for all of them once it finishes.
    QList<StorageCallback> waiting;
};

QHash<int, WebRequest> &webRequests()
{
    static QHash<int, WebRequest> requests;
    return requests;
}

/// Registers `request` and returns the number the browser answers it under.
/// Registered before the browser is called, because a mount that fails
/// answers synchronously.
int openRequest(WebRequest request)
{
    static int last{0};
    const int number{++last};
    webRequests().insert(number, std::move(request));
    return number;
}

/// `call` on the request's context, later, unless the context is gone.
template<typename Call>
void deliver(const QPointer<QObject> &context, Call call)
{
    if (!context.isNull()) {
        QMetaObject::invokeMethod(context.data(), std::move(call), Qt::QueuedConnection);
    }
}

QHash<QString, StorageMount> &storageMounts()
{
    static QHash<QString, StorageMount> mounts;
    return mounts;
}

void startPersist(const QString &directory);

/// The operation in flight on `directory` has finished: answers its callers,
/// then starts the write somebody asked for meanwhile.
void finishStorage(const QString &directory, bool succeeded)
{
    auto found{storageMounts().find(directory)};
    if (found == storageMounts().end()) {
        return;
    }
    const QList<StorageCallback> answered{std::exchange(found->running, {})};
    found->busy = false;
    const bool writeWaiting{!found->waiting.isEmpty()};
    for (const StorageCallback &callback : answered) {
        if (callback.done) {
            deliver(callback.context, [done = callback.done, succeeded]() { done(succeeded); });
        }
    }
    // Last: a write that fails at once answers from inside this call.
    if (writeWaiting) {
        startPersist(directory);
    }
}

/// The limit as the browser reads it.
int browserLimit(qsizetype limit)
{
    return static_cast<int>(
        qBound(qsizetype{0}, limit, static_cast<qsizetype>(std::numeric_limits<int>::max())));
}

} // namespace

} // namespace Kerfur

// Each directory is synchronised through IDBFS.syncfs on its own mount.
// FS.syncfs would synchronise every mount at once, and its read direction
// replaces each directory with what IndexedDB holds: a file another store had
// written and not yet stored would be deleted.
// clang-format off
EM_JS(void, kerfurMountBrowserStorage, (const char *path, int request), {
    const directory = UTF8ToString(path);
    let root = null;
    try {
        FS.mkdirTree(directory);
        root = FS.mount(IDBFS, {}, directory);
    } catch (error) {
        console.warn("storage: cannot mount IndexedDB at " + directory + ": " + error);
        _kerfurBrowserStorageDone(request, 0);
        return;
    }
    IDBFS.syncfs(root.mount, true, function(error) {
        if (error) {
            console.warn("storage: cannot read IndexedDB at " + directory + ": " + error);
        }
        _kerfurBrowserStorageDone(request, error ? 0 : 1);
    });
})

EM_JS(void, kerfurPersistBrowserStorage, (const char *path, int request), {
    const directory = UTF8ToString(path);
    let mount = null;
    try {
        mount = FS.lookupPath(directory, {follow_mount: true}).node.mount;
    } catch (error) {
        mount = null;
    }
    if (!mount || mount.type !== IDBFS) {
        console.warn("storage: " + directory + " is not on IndexedDB");
        _kerfurBrowserStorageDone(request, 0);
        return;
    }
    IDBFS.syncfs(mount, false, function(error) {
        if (error) {
            console.warn("storage: cannot write IndexedDB at " + directory + ": " + error);
        }
        _kerfurBrowserStorageDone(request, error ? 0 : 1);
    });
})

// Firefox asks the user, so it is requested once there is something to lose.
EM_JS(void, kerfurRequestDurableBrowserStorage, (), {
    if (typeof navigator === "undefined" || !navigator.storage || !navigator.storage.persist) {
        return;
    }
    navigator.storage.persisted()
        .then(function(persisted) { return persisted || navigator.storage.persist(); })
        .then(function(granted) {
            console.info("storage: browser storage is "
                         + (granted ? "persistent" : "best effort and may be cleared under disk pressure"));
        })
        .catch(function(error) { console.warn("storage: cannot request persistent storage: " + error); });
})

EM_JS(void, kerfurListWebFolder, (const char *folderPath, int request, int limit), {
    const folder = UTF8ToString(folderPath);
    const deliver = function(text) {
        const bytes = new TextEncoder().encode(text || "");
        const size = Math.min(bytes.length, limit);
        const target = _kerfurWebTransferBuffer(request, size);
        if (target) {
            new Uint8Array(wasmMemory.buffer, target, size).set(bytes.subarray(0, size));
        }
        _kerfurWebFolderListed(request, target ? size : 0);
    };
    const read = function(url) {
        return fetch(url, {cache: "no-cache"}).then(function(response) {
            return response.ok ? response.text() : "";
        });
    };
    const isList = function(text) {
        try {
            return Array.isArray(JSON.parse(text));
        } catch (error) {
            return false;
        }
    };
    read(folder + "index.json")
        .then(function(text) { return isList(text) ? text : read(folder); })
        .then(deliver, function(error) {
            console.info("web folder: nothing listed in " + folder + ": " + error);
            deliver("");
        });
})

// A server that answers a missing file with a page sends HTML, which is
// reported as a failure rather than kept as the file.
EM_JS(void, kerfurFetchWebFile, (const char *folderPath, const char *namePath, int request, int limit), {
    const folder = UTF8ToString(folderPath);
    const name = UTF8ToString(namePath);
    let reported = false;
    const finish = function(status, bytes) {
        if (reported) {
            return;
        }
        reported = true;
        if (status === 1) {
            const target = _kerfurWebTransferBuffer(request, bytes.length);
            if (target) {
                new Uint8Array(wasmMemory.buffer, target, bytes.length).set(bytes);
            } else if (bytes.length > 0) {
                status = 0;
            }
        }
        _kerfurWebFileFetched(request, status);
    };
    fetch(folder + encodeURIComponent(name), {cache: "no-cache"})
        .then(function(response) {
            if (!response.ok) {
                throw new Error("HTTP " + response.status);
            }
            const type = (response.headers.get("Content-Type") || "").toLowerCase();
            if (type.startsWith("text/html")) {
                throw new Error("the server sent a page");
            }
            if (Number(response.headers.get("Content-Length") || 0) > limit) {
                finish(2, null);
                return null;
            }
            return response.arrayBuffer();
        })
        .then(function(buffer) {
            if (buffer === null) {
                return;
            }
            if (buffer.byteLength > limit) {
                finish(2, null);
                return;
            }
            finish(1, new Uint8Array(buffer));
        })
        .catch(function(error) {
            console.warn("web folder: cannot fetch " + folder + name + ": " + error);
            finish(0, null);
        });
})
// clang-format on

/// Room for `size` bytes of the reply to `request`, or null when that is more
/// than the request allows or the request is unknown.
extern "C" EMSCRIPTEN_KEEPALIVE char *kerfurWebTransferBuffer(int request, int size)
{
    auto found{Kerfur::webRequests().find(request)};
    if (found == Kerfur::webRequests().end()) {
        return nullptr;
    }
    if (size < 0 || size > found->limit) {
        found->transfer.clear();
        return nullptr;
    }
    found->transfer = QByteArray(size, Qt::Uninitialized);
    return found->transfer.data();
}

extern "C" EMSCRIPTEN_KEEPALIVE void kerfurBrowserStorageDone(int request, int succeeded)
{
    const Kerfur::WebRequest answered{Kerfur::webRequests().take(request)};
    if (!answered.directory.isEmpty()) {
        Kerfur::finishStorage(answered.directory, succeeded != 0);
    }
}

extern "C" EMSCRIPTEN_KEEPALIVE void kerfurWebFolderListed(int request, int size)
{
    Kerfur::WebRequest answered{Kerfur::webRequests().take(request)};
    if (!answered.listed) {
        return;
    }
    QByteArray listing;
    if (size > 0 && size <= answered.transfer.size()) {
        listing = answered.transfer.left(size);
    }
    Kerfur::deliver(answered.context,
                    [listed = std::move(answered.listed), listing = std::move(listing)]() {
                        listed(listing);
                    });
}

extern "C" EMSCRIPTEN_KEEPALIVE void kerfurWebFileFetched(int request, int status)
{
    Kerfur::WebRequest answered{Kerfur::webRequests().take(request)};
    if (!answered.fetched) {
        return;
    }
    Kerfur::WebFetch outcome{Kerfur::WebFetch::Failed};
    QByteArray data;
    if (status == 1) {
        outcome = Kerfur::WebFetch::Fetched;
        data = std::move(answered.transfer);
    } else if (status == 2) {
        outcome = Kerfur::WebFetch::TooLarge;
    }
    Kerfur::deliver(answered.context,
                    [fetched = std::move(answered.fetched), outcome, data = std::move(data)]() {
                        fetched(outcome, data);
                    });
}

namespace Kerfur {

namespace {

void startPersist(const QString &directory)
{
    StorageMount &mount{storageMounts()[directory]};
    mount.busy = true;
    mount.running = std::exchange(mount.waiting, {});
    WebRequest request;
    request.directory = directory;
    const int number{openRequest(std::move(request))};
    kerfurPersistBrowserStorage(directory.toUtf8().constData(), number);
}

} // namespace

void mountBrowserStorage(QObject *context,
                         const QString &directory,
                         std::function<void(bool)> loaded)
{
    if (storageMounts().contains(directory)) {
        qWarning("storage: %s is mounted already", qPrintable(directory));
        if (loaded) {
            deliver(context, [loaded = std::move(loaded)]() { loaded(false); });
        }
        return;
    }
    StorageMount &mount{storageMounts()[directory]};
    mount.busy = true;
    mount.running.append({context, std::move(loaded)});
    WebRequest request;
    request.directory = directory;
    const int number{openRequest(std::move(request))};
    kerfurMountBrowserStorage(directory.toUtf8().constData(), number);
}

void persistBrowserStorage(QObject *context,
                           const QString &directory,
                           std::function<void(bool)> persisted)
{
    auto found{storageMounts().find(directory)};
    if (found == storageMounts().end()) {
        // Never mounted: nothing would keep the change.
        if (persisted) {
            deliver(context, [persisted = std::move(persisted)]() { persisted(false); });
        }
        return;
    }
    found->waiting.append({context, std::move(persisted)});
    if (!found->busy) {
        startPersist(directory);
    }
}

void requestDurableBrowserStorage()
{
    kerfurRequestDurableBrowserStorage();
}

void listWebFolder(QObject *context,
                   const QString &folder,
                   qsizetype limit,
                   std::function<void(const QByteArray &)> listed)
{
    WebRequest request;
    request.context = context;
    request.limit = limit;
    request.listed = std::move(listed);
    const int number{openRequest(std::move(request))};
    kerfurListWebFolder(folder.toUtf8().constData(), number, browserLimit(limit));
}

void fetchWebFile(QObject *context,
                  const QString &folder,
                  const QString &name,
                  qsizetype limit,
                  std::function<void(WebFetch, const QByteArray &)> fetched)
{
    WebRequest request;
    request.context = context;
    request.limit = limit;
    request.fetched = std::move(fetched);
    const int number{openRequest(std::move(request))};
    kerfurFetchWebFile(folder.toUtf8().constData(),
                       name.toUtf8().constData(),
                       number,
                       browserLimit(limit));
}

} // namespace Kerfur

#endif // Q_OS_WASM
