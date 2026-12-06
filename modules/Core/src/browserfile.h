// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_BROWSERFILE_H
#define KERFUR_BROWSERFILE_H

#include <QtGlobal>

#ifdef Q_OS_WASM

#include <QByteArray>
#include <QString>

#include <functional>

namespace Kerfur {

/// The browser's file picker, then `done` with the chosen file's name and
/// bytes, or with an empty name when the picker was cancelled. `nameFilter` is
/// a Qt name filter, such as `Pictures (*.png *.jpg)`.
///
/// The call `QFileDialog::getOpenFileContent` makes on the web, made directly:
/// the dialog class is the only thing this build needs from Qt Widgets, and
/// linking it brings in most of the module.
void openBrowserFile(const QString &nameFilter,
                     std::function<void(const QString &, const QByteArray &)> done);

} // namespace Kerfur

#endif // Q_OS_WASM

#endif // KERFUR_BROWSERFILE_H
