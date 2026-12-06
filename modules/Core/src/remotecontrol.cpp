// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "remotecontrol.h"

#include <QDir>
#include <QFileInfo>
#include <QLatin1StringView>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QTextStream>

#include <array>
#include <cmath>
#include <cstdio>

#ifdef KERFUR_HAS_REMOTE
#include <QLocalServer>
#include <QLocalSocket>

#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace Kerfur {

namespace {

#ifdef KERFUR_HAS_REMOTE

Q_LOGGING_CATEGORY(remoteLog, "kerfur.core.remotecontrol")

/// How long the client waits for Kerfur to accept the connection, and then
/// for each part of the reply.
constexpr int connectTimeoutMs{1000};
constexpr int replyTimeoutMs{3000};
/// How long a socket file left in place is given to answer before it is
/// taken for the leftover of a run that ended without removing it.
constexpr int probeTimeoutMs{250};
/// The most reply lines the client prints before it gives up on the reply.
constexpr int maximumReplyLines{64};
/// Replies a client leaves unread past this close its connection.
constexpr qint64 maximumUnreadReplyBytes{64 * 1024};

#endif

struct CommandSpec
{
    QLatin1StringView name;
    RemoteAction action;
    QLatin1StringView arguments;
    QLatin1StringView meaning;
};

// In the order `help` lists them.
constexpr std::array commandSpecs{
    CommandSpec{"meow"_L1, RemoteAction::Meow, ""_L1, "meow, as a left click or a touch does"_L1},
    CommandSpec{"wink"_L1,
                RemoteAction::Wink,
                "[seconds]"_L1,
                "close one eye, as holding the right button does (1 s by default, 60 at most)"_L1},
    CommandSpec{"greet"_L1,
                RemoteAction::Greet,
                ""_L1,
                "show the pleased face of a greeting, as the middle button does"_L1},
    CommandSpec{"angry"_L1,
                RemoteAction::Angry,
                ""_L1,
                "turn angry, as the back button (mouse 4) does"_L1},
    CommandSpec{"anim"_L1,
                RemoteAction::Anim,
                ""_L1,
                "play the blink loop with the mouth opening, as the forward button (mouse 5) does"_L1},
    CommandSpec{"image"_L1,
                RemoteAction::Image,
                ""_L1,
                "show one of your images in place of the face, as the P key does"_L1},
    CommandSpec{"help"_L1, RemoteAction::Help, ""_L1, "list these commands"_L1},
};

RemoteCommand refusal(const QString &problem)
{
    RemoteCommand command;
    command.problem = problem;
    return command;
}

} // namespace

RemoteControl::RemoteControl(QObject *parent) : RemoteControl{socketPath(), parent} {}

RemoteControl::RemoteControl(const QString &path, QObject *parent) : QObject{parent}
{
#ifdef KERFUR_HAS_REMOTE
    listen(path);
#else
    Q_UNUSED(path)
#endif
}

// The server is a child: deleting it closes the socket and removes its file.
RemoteControl::~RemoteControl() = default;

QString RemoteControl::socketPath()
{
    const QString directory{QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)};
    if (directory.isEmpty()) {
        return {};
    }
    return QDir{directory}.filePath(u"kerfur.sock"_s);
}

QString RemoteControl::clientOption()
{
    return u"--remote"_s;
}

bool RemoteControl::isClientCall(int argc, char **argv)
{
    return argc > 1 && argv[1] != nullptr && QLatin1StringView{argv[1]} == clientOption();
}

RemoteCommand RemoteControl::parse(QStringView line)
{
    const QStringList words{line.toString().simplified().split(u' ', Qt::SkipEmptyParts)};
    if (words.isEmpty()) {
        return refusal(u"empty command (try help)"_s);
    }
    const QString name{words.first().toLower()};
    const QStringList arguments{words.mid(1)};

    for (const CommandSpec &spec : commandSpecs) {
        if (name != spec.name) {
            continue;
        }
        if (spec.action != RemoteAction::Wink) {
            if (!arguments.isEmpty()) {
                return refusal(u"%1 takes no argument"_s.arg(spec.name));
            }
            RemoteCommand command;
            command.action = spec.action;
            return command;
        }

        if (arguments.size() > 1) {
            return refusal(u"wink takes one argument, the seconds"_s);
        }
        double seconds{defaultWinkSeconds};
        if (!arguments.isEmpty()) {
            bool number{false};
            seconds = arguments.first().toDouble(&number);
            if (!number || !std::isfinite(seconds) || seconds <= 0.0 ||
                seconds > maximumWinkSeconds) {
                return refusal(u"wink takes a number of seconds above 0 and up to %1"_s.arg(
                    maximumWinkSeconds));
            }
        }
        RemoteCommand command;
        command.action = RemoteAction::Wink;
        command.seconds = seconds;
        return command;
    }
    return refusal(u"unknown command '%1' (try help)"_s.arg(name));
}

QStringList RemoteControl::help()
{
    QStringList lines;
    for (const CommandSpec &spec : commandSpecs) {
        const QString usage{spec.arguments.isEmpty()
                                ? QString{spec.name}
                                : QString{spec.name} + u' ' + QString{spec.arguments}};
        lines.append(u"%1  %2"_s.arg(usage, -15).arg(spec.meaning));
    }
    return lines;
}

int RemoteControl::send(const QStringList &words, const QString &path)
{
    QTextStream out{stdout};
    QTextStream err{stderr};

    const QString line{words.isEmpty() ? u"help"_s : words.join(u' ')};
    if (line.contains(u'\n') || line.contains(u'\r')) {
        err << "kerfur: a command is a single line\n";
        return clientRefused;
    }
    QByteArray bytes{line.toUtf8()};
    bytes.append('\n');
    if (bytes.size() > maximumLineBytes) {
        err << "kerfur: a command is at most " << (maximumLineBytes - 1) << " bytes\n";
        return clientRefused;
    }

#ifdef KERFUR_HAS_REMOTE
    if (path.isEmpty()) {
        err << "kerfur: there is no runtime directory to find Kerfur's socket in\n";
        return clientUnreachable;
    }

    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(connectTimeoutMs)) {
        if (socket.error() == QLocalSocket::ServerNotFoundError) {
            err << "kerfur: Kerfur is not running (there is no " << path << ")\n";
        } else {
            err << "kerfur: no Kerfur answers on " << path << " (" << socket.errorString() << ")\n";
        }
        return clientUnreachable;
    }
    socket.write(bytes);
    if (!socket.waitForBytesWritten(replyTimeoutMs)) {
        err << "kerfur: the command could not be sent (" << socket.errorString() << ")\n";
        return clientUnreachable;
    }

    for (int count{0}; count < maximumReplyLines; ++count) {
        while (!socket.canReadLine()) {
            if (!socket.waitForReadyRead(replyTimeoutMs)) {
                err << "kerfur: no reply from Kerfur\n";
                return clientUnreachable;
            }
        }
        const QString reply{QString::fromUtf8(socket.readLine(maximumLineBytes)).trimmed()};
        if (reply == "ok"_L1) {
            return clientDone;
        }
        if (reply.startsWith("error: "_L1)) {
            err << "kerfur: " << reply.sliced(7) << '\n';
            return clientRefused;
        }
        out << reply << '\n';
    }
    err << "kerfur: the reply from Kerfur never ended\n";
    return clientUnreachable;
#else
    Q_UNUSED(path)
    err << "kerfur: remote commands exist on Linux only\n";
    return clientUnreachable;
#endif
}

#ifdef KERFUR_HAS_REMOTE

bool RemoteControl::connectedBy(qintptr descriptor, uid_t user)
{
    if (descriptor < 0) {
        return false;
    }
    ucred credentials{};
    socklen_t length{sizeof(credentials)};
    if (::getsockopt(static_cast<int>(descriptor), SOL_SOCKET, SO_PEERCRED, &credentials, &length) !=
            0 ||
        length != sizeof(credentials)) {
        return false;
    }
    return credentials.uid == user;
}

void RemoteControl::listen(const QString &path)
{
    if (path.isEmpty()) {
        qCWarning(remoteLog) << "no runtime directory: remote commands are off";
        return;
    }

    // Qt binds an access restricted socket under a temporary name and
    // renames it onto `path`, which would replace a running Kerfur's socket
    // without an error. So the path is probed first: a socket that answers
    // belongs to a Kerfur still running, which keeps it, and one nobody
    // answers on is what a run that crashed leaves behind.
    if (QFileInfo::exists(path)) {
        QLocalSocket probe;
        probe.connectToServer(path);
        if (probe.waitForConnected(probeTimeoutMs)) {
            probe.abort();
            qCWarning(remoteLog) << "another Kerfur listens on" << path
                                 << ": remote commands go to it";
            return;
        }
        QLocalServer::removeServer(path);
    }

    auto *server{new QLocalServer{this}};
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(path)) {
        qCWarning(remoteLog) << "cannot listen on" << path << ":" << server->errorString();
        delete server;
        return;
    }

    m_server = server;
    connect(m_server, &QLocalServer::newConnection, this, &RemoteControl::acceptClients);
    qCInfo(remoteLog) << "remote commands on" << path;
}

void RemoteControl::acceptClients()
{
    while (QLocalSocket * client{m_server->nextPendingConnection()}) {
        connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);

        // Checked before anything is read or counted, so that only the owner
        // ever takes a place among the clients.
        if (!connectedBy(client->socketDescriptor(), ::getuid())) {
            qCWarning(remoteLog) << "refused a connection from another user";
            client->abort();
            client->deleteLater();
            continue;
        }
        if (m_clients >= maximumClients) {
            client->write("error: too many connections\n");
            client->disconnectFromServer();
            continue;
        }

        ++m_clients;
        connect(client, &QObject::destroyed, this, [this]() { --m_clients; });
        connect(client, &QLocalSocket::readyRead, this, [this, client]() { readLines(client); });
        if (client->bytesAvailable() > 0) {
            readLines(client);
        }
    }
}

void RemoteControl::readLines(QLocalSocket *client)
{
    if (client->state() != QLocalSocket::ConnectedState) {
        return;
    }
    while (client->canReadLine()) {
        // At most `maximumLineBytes`: readLine keeps one byte of its size
        // for a terminating null.
        const QByteArray line{client->readLine(maximumLineBytes + 1)};
        if (!line.endsWith('\n')) {
            refuseLongLine(client);
            return;
        }
        client->write(run(parse(QString::fromUtf8(line))));
        // Qt closes a connection once the client stops writing, as
        // `echo meow | socat ...` does after its command, and drops any reply
        // not yet sent. Flushing sends the reply first.
        client->flush();
        if (client->bytesToWrite() > maximumUnreadReplyBytes) {
            client->abort();
            return;
        }
    }
    // What is left holds no newline and is already too long to end within
    // the limit.
    if (client->bytesAvailable() >= maximumLineBytes) {
        refuseLongLine(client);
    }
}

void RemoteControl::refuseLongLine(QLocalSocket *client)
{
    client->write("error: a line is at most " + QByteArray::number(maximumLineBytes - 1) +
                  " bytes\n");
    client->disconnectFromServer();
}

QByteArray RemoteControl::run(const RemoteCommand &command)
{
    switch (command.action) {
    case RemoteAction::Invalid:
        return "error: " + command.problem.toUtf8() + '\n';
    case RemoteAction::Help:
        return help().join(u'\n').toUtf8() + "\nok\n";
    case RemoteAction::Meow:
        qCInfo(remoteLog) << "meow";
        emit meowRequested();
        break;
    case RemoteAction::Wink:
        qCInfo(remoteLog) << "wink for" << command.seconds << "s";
        emit winkRequested(command.seconds);
        break;
    case RemoteAction::Greet:
        qCInfo(remoteLog) << "greet";
        emit greetRequested();
        break;
    case RemoteAction::Angry:
        qCInfo(remoteLog) << "angry";
        emit angryRequested();
        break;
    case RemoteAction::Anim:
        qCInfo(remoteLog) << "anim";
        emit animRequested();
        break;
    case RemoteAction::Image:
        qCInfo(remoteLog) << "image";
        emit imageRequested();
        break;
    }
    return "ok\n";
}

#endif // KERFUR_HAS_REMOTE

} // namespace Kerfur
