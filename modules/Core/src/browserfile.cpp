// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "browserfile.h"

#ifdef Q_OS_WASM

#include <QtGui/private/qwasmlocalfileaccess_p.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace Kerfur {

void openBrowserFile(const QString &nameFilter,
                     std::function<void(const QString &, const QByteArray &)> done)
{
    struct Pending
    {
        QString name;
        QByteArray content;
        std::function<void(const QString &, const QByteArray &)> done;
    };
    const auto pending{std::make_shared<Pending>()};
    pending->done = std::move(done);

    QWasmLocalFileAccess::openFile(
        nameFilter.toStdString(),
        [pending](bool fileSelected) {
            if (!fileSelected) {
                pending->done(QString{}, QByteArray{});
            }
        },
        [pending](std::uint64_t size, const std::string &name) -> char * {
            if (size > static_cast<std::uint64_t>(QByteArray::maxSize())) {
                return nullptr;
            }
            pending->name = QString::fromStdString(name);
            pending->content.resize(static_cast<qsizetype>(size));
            return pending->content.data();
        },
        [pending]() { pending->done(pending->name, pending->content); });
}

} // namespace Kerfur

#endif // Q_OS_WASM
