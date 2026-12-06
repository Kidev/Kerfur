// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_WEBFOLDER_H
#define KERFUR_WEBFOLDER_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <functional>

class QObject;

namespace Kerfur {

/// The longest file name taken from a listing or kept in a library.
inline constexpr qsizetype maximumFileNameLength{255};

/// The file names a listing of a folder beside the web page names: either a
/// JSON array of names (the folder's `index.json`), or the HTML page a web
/// server generates for the folder, whose relative links are taken as names.
/// Names are returned as listed, unchecked.
QStringList namesInListing(const QByteArray &listing);

/// Whether `name` is a plain file name whose suffix, in lower case, is one of
/// `suffixes`: no folder, no leading dot, no control character, at most
/// `maximumFileNameLength` long.
bool isPlainFileName(const QString &name, const QStringList &suffixes);

/// What the browser reports for one file fetched from a folder beside the
/// page.
enum class WebFetch {
    /// The network or the server failed, or the server sent a page.
    Failed,
    Fetched,
    /// Larger than the limit asked for: refused without being read.
    TooLarge,
};

#ifdef Q_OS_WASM

// Every callback below runs later, on `context`'s thread, and never once
// `context` is destroyed. The browser holds the bytes of a reply until the
// callback takes them, one buffer per request.

/// Mounts `directory` on IndexedDB and reads it back, then `loaded` with
/// whether the read succeeded. A directory written before it is loaded loses
/// the writes to that read. Each directory is mounted once.
///
/// Every directory is read and written on its own, as its own IndexedDB
/// database, so mounting or writing one never touches another.
void mountBrowserStorage(QObject *context,
                         const QString &directory,
                         std::function<void(bool)> loaded);

/// Writes `directory` back to IndexedDB, then `persisted` with whether the
/// browser stored it. `persisted` may be empty. The operations of one
/// directory run one at a time, its mount first. A write asked for while
/// another runs waits for it, and one write then answers everybody who asked
/// meanwhile.
void persistBrowserStorage(QObject *context,
                           const QString &directory,
                           std::function<void(bool)> persisted);

/// Asks the browser to stop clearing the site's storage under disk pressure.
/// A browser that already granted it is not asked again.
void requestDurableBrowserStorage();

/// Reads the listing of `folder`, relative to the page and ending in a slash:
/// its `index.json` when that is a JSON array, or else the page the server
/// generates for the folder. `listed` gets at most `limit` bytes of it, and
/// an empty listing when neither can be read.
void listWebFolder(QObject *context,
                   const QString &folder,
                   qsizetype limit,
                   std::function<void(const QByteArray &)> listed);

/// Fetches `name` from `folder`. A file larger than `limit` is reported as
/// `WebFetch::TooLarge` and left unread.
void fetchWebFile(QObject *context,
                  const QString &folder,
                  const QString &name,
                  qsizetype limit,
                  std::function<void(WebFetch, const QByteArray &)> fetched);

#endif // Q_OS_WASM

} // namespace Kerfur

#endif // KERFUR_WEBFOLDER_H
