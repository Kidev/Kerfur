// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef KERFUR_REMOTECONTROL_H
#define KERFUR_REMOTECONTROL_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QtQml/qqmlregistration.h>

#ifdef KERFUR_HAS_REMOTE
#include <sys/types.h>
#endif

class QLocalServer;
class QLocalSocket;

namespace Kerfur {

class FeedStream;

/// What a remote command asks for. Each face action stands for an input on
/// the face; each stream action reads or changes the `FeedStream`.
enum class RemoteAction {
    Invalid, ///< Nothing: the line was refused, `RemoteCommand::problem` says why.
    Help,    ///< The list of commands, sent back to the caller.
    Meow,    ///< The left button, or a touch.
    Wink,    ///< The right button, held for `RemoteCommand::seconds`.
    Greet,   ///< The middle button.
    Angry,   ///< The back button (mouse 4).
    Anim,    ///< The forward button (mouse 5).
    Image,   ///< The P key.
    StreamStatus,  ///< The stream's state and settings, sent back to the caller.
    StreamOn,      ///< Starts the stream.
    StreamOff,     ///< Stops the stream.
    StreamTo,      ///< Sets the stream's address to `RemoteCommand::address`.
    StreamOverlay, ///< Draws the overlay on the stream, or stops, as `RemoteCommand::on` says.
    StreamAudio,   ///< Sends the microphone with the stream, or stops, as `RemoteCommand::on` says.
};

/// One command line, parsed.
struct RemoteCommand
{
    RemoteAction action{RemoteAction::Invalid};
    /// How long a wink lasts. Zero for every other action.
    double seconds{0.0};
    /// Where the stream goes, for StreamTo. Empty for every other action.
    QString address;
    /// On or off, for StreamOverlay and StreamAudio.
    bool on{false};
    /// Why the line was refused. Empty unless `action` is Invalid.
    QString problem;
};

/// Commands from outside the window, read from a Unix socket at
/// `socketPath()`: one command per line, answered with any lines of output
/// and then `ok`, or with a single `error: <why>` line.
///
/// The socket accepts connections from the user Kerfur runs as, and from
/// nobody else: it lives in that user's runtime directory, its file is
/// readable and writable by its owner only, and every connection is checked
/// against the peer's credentials before anything it sends is read. Another
/// machine reaches it only through a login on this one.
///
/// The same executable is the client: `Kerfur --remote <command>` sends one
/// command and prints the reply (see `isClientCall` and `send`).
///
/// The socket exists on Linux only. Elsewhere the object is built and never
/// emits, so QML connects to it on every platform.
class RemoteControl : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Remote)
    QML_SINGLETON

public:
    /// The longest line read, newline included. A longer one closes the
    /// connection.
    static constexpr qsizetype maximumLineBytes{256};
    /// Connections served at once. One more is answered with an error and
    /// closed.
    static constexpr int maximumClients{8};
    /// A wink sent without a duration lasts this long.
    static constexpr double defaultWinkSeconds{1.0};
    /// The longest wink a command may ask for.
    static constexpr double maximumWinkSeconds{60.0};

    /// `send` results, as the client's exit status.
    static constexpr int clientDone{0};
    static constexpr int clientRefused{1};
    static constexpr int clientUnreachable{2};

    /// Listens on `socketPath()`, with stream commands going to
    /// `FeedStream::instance()`.
    explicit RemoteControl(QObject *parent = nullptr);
    /// Listens on `path`, and refuses stream commands.
    explicit RemoteControl(const QString &path, QObject *parent = nullptr);
    /// Listens on `path`, with stream commands going to `stream`.
    RemoteControl(const QString &path, FeedStream *stream, QObject *parent = nullptr);
    ~RemoteControl() override;

    /// `kerfur.sock` in the user's runtime directory, or empty when the
    /// platform offers none.
    static QString socketPath();

    /// The option, first on the command line, that runs the executable as
    /// the client.
    static QString clientOption();

    /// Whether this command line runs the client. Read before any
    /// application object exists, because the client needs no window.
    static bool isClientCall(int argc, char **argv);

    /// Parses `line`: a command name and its arguments, separated by white
    /// space, with case ignored.
    static RemoteCommand parse(QStringView line);

    /// Every command with its arguments and the input it stands for, one per
    /// line, as `help` answers.
    static QStringList help();

    /// Sends `words`, joined by spaces, as one command to the socket at
    /// `path`, and prints the reply: its output lines on standard output, an
    /// error on standard error. No words sends `help`. Blocks until the reply
    /// or a timeout. Returns `clientDone`, `clientRefused` (the command, or
    /// its line, was refused) or `clientUnreachable` (no Kerfur answered).
    static int send(const QStringList &words, const QString &path);

#ifdef KERFUR_HAS_REMOTE
    /// Whether the peer of the connected Unix socket `descriptor` runs as
    /// `user`. False whenever the credentials cannot be read.
    static bool connectedBy(qintptr descriptor, uid_t user);
#endif

    /// Whether the socket is open: false on a platform without one, without
    /// a runtime directory, or while another Kerfur holds the socket.
    bool isListening() const { return m_server != nullptr; }

signals:
    void meowRequested();
    void winkRequested(double seconds);
    void greetRequested();
    void angryRequested();
    void animRequested();
    void imageRequested();

private:
    void listen(const QString &path);
    void acceptClients();
    void readLines(QLocalSocket *client);
    void refuseLongLine(QLocalSocket *client);
    QByteArray run(const RemoteCommand &command);

    QByteArray runStream(const RemoteCommand &command);

    QLocalServer *m_server{nullptr};
    FeedStream *m_stream{nullptr};
    int m_clients{0};
};

} // namespace Kerfur

#endif // KERFUR_REMOTECONTROL_H
