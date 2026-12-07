// SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "remotecontrol.h"

#include "feedstream.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFile>
#include <QLocalSocket>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace Kerfur;

namespace {

/// One spy per command signal, to tell which command, if any, went through.
struct Spies
{
    explicit Spies(RemoteControl *remote)
        : meow{remote, &RemoteControl::meowRequested}
        , wink{remote, &RemoteControl::winkRequested}
        , greet{remote, &RemoteControl::greetRequested}
        , angry{remote, &RemoteControl::angryRequested}
        , anim{remote, &RemoteControl::animRequested}
        , image{remote, &RemoteControl::imageRequested}
    {}

    qsizetype total() const
    {
        return meow.count() + wink.count() + greet.count() + angry.count() + anim.count() +
               image.count();
    }

    QSignalSpy meow;
    QSignalSpy wink;
    QSignalSpy greet;
    QSignalSpy angry;
    QSignalSpy anim;
    QSignalSpy image;
};

/// A client connected to `path`, or one that failed to connect.
std::unique_ptr<QLocalSocket> connectTo(const QString &path)
{
    auto socket{std::make_unique<QLocalSocket>()};
    socket->connectToServer(path);
    socket->waitForConnected(1000);
    return socket;
}

/// The next reply line from `socket`, newline removed, or empty when none
/// came.
QByteArray replyFrom(QLocalSocket &socket)
{
    const QDeadlineTimer deadline{2000};
    while (!socket.canReadLine() && socket.state() == QLocalSocket::ConnectedState &&
           !deadline.hasExpired()) {
        QTest::qWait(5);
    }
    if (!socket.canReadLine()) {
        return {};
    }
    return socket.readLine().chopped(1);
}

/// Every reply line up to `ok`, or up to and including an `error:` line.
QStringList repliesFrom(QLocalSocket &socket)
{
    QStringList lines;
    for (QByteArray line{replyFrom(socket)}; !line.isEmpty(); line = replyFrom(socket)) {
        lines.append(QString::fromUtf8(line));
        if (line == "ok" || line.startsWith("error: ")) {
            break;
        }
    }
    return lines;
}

/// Fills `address` with `path`. False when the path does not fit.
bool unixAddress(const QString &path, sockaddr_un &address)
{
    const QByteArray name{QFile::encodeName(path)};
    address = sockaddr_un{};
    address.sun_family = AF_UNIX;
    if (static_cast<std::size_t>(name.size()) >= sizeof(address.sun_path)) {
        return false;
    }
    std::copy(name.cbegin(), name.cend(), address.sun_path);
    return true;
}

/// Leaves a socket file at `path` that nothing listens on, as a run that
/// crashed would.
bool leaveStaleSocket(const QString &path)
{
    sockaddr_un address{};
    if (!unixAddress(path, address)) {
        return false;
    }
    const int descriptor{::socket(AF_UNIX, SOCK_STREAM, 0)};
    if (descriptor < 0) {
        return false;
    }
    const bool bound{
        ::bind(descriptor, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0};
    ::close(descriptor);
    return bound && QFile::exists(path);
}

} // namespace

/// The socket that lets a shell on the same machine work the face. It must
/// reach only its owner, run exactly the commands the face has buttons for,
/// and never take the socket from a Kerfur that is still running.
class TestRemoteControl : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void everyCommandParses_data();
    void everyCommandParses();
    void caseAndSpacesAreIgnored();
    void winkTakesSecondsWithinBounds_data();
    void winkTakesSecondsWithinBounds();
    void winkRefusesBadSeconds_data();
    void winkRefusesBadSeconds();
    void argumentsToOtherCommandsAreRefused();
    void unknownAndEmptyLinesAreRefused();
    void streamArgumentsAreChecked_data();
    void streamArgumentsAreChecked();
    void streamAddressKeepsItsCase();
    void helpListsEveryCommand();
    void onlyTheFirstArgumentRunsTheClient();

    void commandReachesItsSignal();
    void refusedCommandEmitsNothing();
    void helpRepliesWithTheList();
    void replyReachesAClientThatStoppedWriting();
    void lineAtTheLimitIsRead();
    void lineOverTheLimitClosesTheConnection();
    void clientsUpToTheLimitAreServed();
    void clientPastTheLimitIsRefused();
    void peerOfTheSameUserIsAdmitted();
    void peerOfAnotherUserIsRefused();
    void socketFileIsOwnerOnly();
    void socketFileGoesWithTheServer();
    void staleSocketFileIsReplaced();
    void liveServerKeepsItsSocket();

    void streamCommandsReachTheStream();
    void streamOnIsRefusedWhenItCannotStart();
    void streamCommandsAreRefusedWithoutAStream();

    void clientReportsEachOutcome();
    void clientRefusesAMultiLineCommand();

private:
    QString socketIn(const QTemporaryDir &directory) const;

    std::unique_ptr<QTemporaryDir> m_directory;
};

void TestRemoteControl::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("kidev"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_remotecontrol"));
}

void TestRemoteControl::init()
{
    QSettings{}.remove(QStringLiteral("Stream"));
    m_directory = std::make_unique<QTemporaryDir>();
    QVERIFY(m_directory->isValid());
}

QString TestRemoteControl::socketIn(const QTemporaryDir &directory) const
{
    return directory.filePath(QStringLiteral("kerfur.sock"));
}

void TestRemoteControl::everyCommandParses_data()
{
    QTest::addColumn<QString>("line");
    QTest::addColumn<int>("action");
    const auto row{[](const char *name, RemoteAction action) {
        QTest::newRow(name) << QString::fromLatin1(name) << static_cast<int>(action);
    }};
    row("meow", RemoteAction::Meow);
    row("wink", RemoteAction::Wink);
    row("greet", RemoteAction::Greet);
    row("angry", RemoteAction::Angry);
    row("anim", RemoteAction::Anim);
    row("image", RemoteAction::Image);
    row("help", RemoteAction::Help);
    row("stream", RemoteAction::StreamStatus);
    row("stream status", RemoteAction::StreamStatus);
    row("stream on", RemoteAction::StreamOn);
    row("stream off", RemoteAction::StreamOff);
    row("stream to rtsp://frigate:8554/kerfur", RemoteAction::StreamTo);
    row("stream overlay on", RemoteAction::StreamOverlay);
    row("stream audio off", RemoteAction::StreamAudio);
}

void TestRemoteControl::everyCommandParses()
{
    QFETCH(QString, line);
    QFETCH(int, action);
    const RemoteCommand command{RemoteControl::parse(line)};
    QCOMPARE(static_cast<int>(command.action), action);
    QVERIFY(command.problem.isEmpty());
}

void TestRemoteControl::caseAndSpacesAreIgnored()
{
    QCOMPARE(RemoteControl::parse(u"  MeOw \r\n").action, RemoteAction::Meow);
    const RemoteCommand wink{RemoteControl::parse(u"\tWINK   2 ")};
    QCOMPARE(wink.action, RemoteAction::Wink);
    QCOMPARE(wink.seconds, 2.0);
}

void TestRemoteControl::winkTakesSecondsWithinBounds_data()
{
    QTest::addColumn<QString>("line");
    QTest::addColumn<double>("seconds");
    QTest::newRow("default") << QStringLiteral("wink") << RemoteControl::defaultWinkSeconds;
    QTest::newRow("fraction") << QStringLiteral("wink 2.5") << 2.5;
    QTest::newRow("short") << QStringLiteral("wink 0.01") << 0.01;
    QTest::newRow("longest") << QStringLiteral("wink 60") << RemoteControl::maximumWinkSeconds;
}

void TestRemoteControl::winkTakesSecondsWithinBounds()
{
    QFETCH(QString, line);
    QFETCH(double, seconds);
    const RemoteCommand command{RemoteControl::parse(line)};
    QCOMPARE(command.action, RemoteAction::Wink);
    QCOMPARE(command.seconds, seconds);
}

void TestRemoteControl::winkRefusesBadSeconds_data()
{
    QTest::addColumn<QString>("line");
    QTest::newRow("zero") << QStringLiteral("wink 0");
    QTest::newRow("negative") << QStringLiteral("wink -1");
    QTest::newRow("too long") << QStringLiteral("wink 60.5");
    QTest::newRow("not a number") << QStringLiteral("wink abc");
    QTest::newRow("nan") << QStringLiteral("wink nan");
    QTest::newRow("infinity") << QStringLiteral("wink inf");
    QTest::newRow("suffix") << QStringLiteral("wink 2s");
    QTest::newRow("comma") << QStringLiteral("wink 2,5");
    QTest::newRow("two arguments") << QStringLiteral("wink 1 2");
}

void TestRemoteControl::winkRefusesBadSeconds()
{
    QFETCH(QString, line);
    const RemoteCommand command{RemoteControl::parse(line)};
    QCOMPARE(command.action, RemoteAction::Invalid);
    QCOMPARE(command.seconds, 0.0);
    QVERIFY(!command.problem.isEmpty());
}

void TestRemoteControl::argumentsToOtherCommandsAreRefused()
{
    for (const char *line : {"meow now", "greet x", "angry 1", "anim 2", "image a.png", "help me"}) {
        const RemoteCommand command{RemoteControl::parse(QString::fromLatin1(line))};
        QCOMPARE(command.action, RemoteAction::Invalid);
        QVERIFY2(!command.problem.isEmpty(), line);
    }
}

void TestRemoteControl::unknownAndEmptyLinesAreRefused()
{
    for (const char *line : {"", "   ", "\n", "purr", "meowmeow", "left", "p"}) {
        const RemoteCommand command{RemoteControl::parse(QString::fromLatin1(line))};
        QCOMPARE(command.action, RemoteAction::Invalid);
        QVERIFY2(!command.problem.isEmpty(), line);
    }
}

void TestRemoteControl::streamArgumentsAreChecked_data()
{
    QTest::addColumn<QString>("line");
    QTest::newRow("unknown verb") << QStringLiteral("stream maybe");
    QTest::newRow("on with more") << QStringLiteral("stream on now");
    QTest::newRow("to alone") << QStringLiteral("stream to");
    QTest::newRow("to http") << QStringLiteral("stream to http://frigate/kerfur");
    QTest::newRow("to a file") << QStringLiteral("stream to file:///tmp/kerfur.mp4");
    QTest::newRow("to two words") << QStringLiteral("stream to rtsp://frigate/a b");
    QTest::newRow("overlay alone") << QStringLiteral("stream overlay");
    QTest::newRow("overlay maybe") << QStringLiteral("stream overlay maybe");
    QTest::newRow("audio number") << QStringLiteral("stream audio 1");
    QTest::newRow("unknown setting") << QStringLiteral("stream sideways on");
}

void TestRemoteControl::streamArgumentsAreChecked()
{
    QFETCH(QString, line);
    const RemoteCommand command{RemoteControl::parse(line)};
    QCOMPARE(command.action, RemoteAction::Invalid);
    QVERIFY(!command.problem.isEmpty());
    QVERIFY(command.address.isEmpty());
}

/// The words of a command ignore case, and the address keeps its own: a
/// path on a server is case sensitive.
void TestRemoteControl::streamAddressKeepsItsCase()
{
    const RemoteCommand command{RemoteControl::parse(u"STREAM To rtsp://Frigate:8554/Kerfur")};
    QCOMPARE(command.action, RemoteAction::StreamTo);
    QCOMPARE(command.address, QStringLiteral("rtsp://Frigate:8554/Kerfur"));

    const RemoteCommand overlay{RemoteControl::parse(u"stream OVERLAY On")};
    QCOMPARE(overlay.action, RemoteAction::StreamOverlay);
    QVERIFY(overlay.on);
    QVERIFY(!RemoteControl::parse(u"stream audio off").on);
}

void TestRemoteControl::helpListsEveryCommand()
{
    const QStringList lines{RemoteControl::help()};
    const QString all{lines.join(u'\n')};
    for (const char *name : {"meow", "wink", "greet", "angry", "anim", "image", "stream", "help"}) {
        QVERIFY2(all.contains(QString::fromLatin1(name)), name);
    }
    for (const QString &line : lines) {
        QVERIFY(!line.contains(u'\n'));
        QVERIFY(!line.startsWith(QStringLiteral("ok")));
        QVERIFY(!line.startsWith(QStringLiteral("error: ")));
    }
}

void TestRemoteControl::onlyTheFirstArgumentRunsTheClient()
{
    char program[]{"kerfur"};
    char remote[]{"--remote"};
    char meow[]{"meow"};
    char light[]{"--light"};
    char lookalike[]{"--remote=meow"};

    char *client[]{program, remote, meow, nullptr};
    QVERIFY(RemoteControl::isClientCall(3, client));

    char *alone[]{program, nullptr};
    QVERIFY(!RemoteControl::isClientCall(1, alone));
    char *later[]{program, light, remote, meow, nullptr};
    QVERIFY(!RemoteControl::isClientCall(4, later));
    char *joined[]{program, lookalike, nullptr};
    QVERIFY(!RemoteControl::isClientCall(2, joined));
    char *programOnly[]{remote, nullptr};
    QVERIFY(!RemoteControl::isClientCall(1, programOnly));
}

void TestRemoteControl::commandReachesItsSignal()
{
    RemoteControl remote{socketIn(*m_directory)};
    QVERIFY(remote.isListening());
    const Spies spies{&remote};

    const auto client{connectTo(socketIn(*m_directory))};
    QVERIFY(client->state() == QLocalSocket::ConnectedState);

    client->write("meow\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(spies.meow.count(), 1);

    client->write("wink 2.5\nangry\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(spies.wink.count(), 1);
    QCOMPARE(spies.wink.first().first().toDouble(), 2.5);
    QCOMPARE(spies.angry.count(), 1);
    QCOMPARE(spies.total(), 3);
}

void TestRemoteControl::refusedCommandEmitsNothing()
{
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};
    const auto client{connectTo(socketIn(*m_directory))};

    client->write("purr\nwink 90\nmeow loudly\n");
    for (int line{0}; line < 3; ++line) {
        QVERIFY(replyFrom(*client).startsWith("error: "));
    }
    QCOMPARE(spies.total(), 0);
    QCOMPARE(client->state(), QLocalSocket::ConnectedState);
}

void TestRemoteControl::helpRepliesWithTheList()
{
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};
    const auto client{connectTo(socketIn(*m_directory))};

    client->write("help\n");
    QStringList lines;
    for (QByteArray line{replyFrom(*client)}; line != "ok"; line = replyFrom(*client)) {
        QVERIFY(!line.isEmpty());
        lines.append(QString::fromUtf8(line));
    }
    QCOMPARE(lines, RemoteControl::help());
    QCOMPARE(spies.total(), 0);
}

void TestRemoteControl::replyReachesAClientThatStoppedWriting()
{
    // As `echo meow | socat - UNIX-CONNECT:...` does: the command, then the
    // end of the client's input, then a wait for the reply.
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};

    sockaddr_un address{};
    QVERIFY(unixAddress(socketIn(*m_directory), address));
    const int descriptor{::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0)};
    QVERIFY(descriptor >= 0);
    QCOMPARE(::connect(descriptor, reinterpret_cast<const sockaddr *>(&address), sizeof(address)),
             0);
    const QByteArray command{"meow\n"};
    QCOMPARE(::write(descriptor, command.constData(), static_cast<std::size_t>(command.size())),
             static_cast<ssize_t>(command.size()));
    QCOMPARE(::shutdown(descriptor, SHUT_WR), 0);

    QByteArray reply;
    const QDeadlineTimer deadline{2000};
    while (!deadline.hasExpired()) {
        char buffer[64]{};
        const ssize_t received{::read(descriptor, buffer, sizeof(buffer))};
        if (received == 0) {
            break;
        }
        if (received > 0) {
            reply.append(buffer, received);
        } else {
            QTest::qWait(5);
        }
    }
    ::close(descriptor);

    QCOMPARE(reply, QByteArray{"ok\n"});
    QCOMPARE(spies.meow.count(), 1);
}

void TestRemoteControl::lineAtTheLimitIsRead()
{
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};
    const auto client{connectTo(socketIn(*m_directory))};

    QByteArray line{"meow"};
    line.append(RemoteControl::maximumLineBytes - line.size() - 1, ' ');
    line.append('\n');
    QCOMPARE(line.size(), RemoteControl::maximumLineBytes);

    client->write(line);
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(spies.meow.count(), 1);
    QCOMPARE(client->state(), QLocalSocket::ConnectedState);
}

void TestRemoteControl::lineOverTheLimitClosesTheConnection()
{
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};
    const auto client{connectTo(socketIn(*m_directory))};

    QByteArray line{"meow"};
    line.append(RemoteControl::maximumLineBytes - line.size(), ' ');
    line.append('\n');
    QCOMPARE(line.size(), RemoteControl::maximumLineBytes + 1);

    client->write(line);
    QVERIFY(replyFrom(*client).startsWith("error: "));
    QTRY_COMPARE_WITH_TIMEOUT(client->state(), QLocalSocket::UnconnectedState, 2000);
    QCOMPARE(spies.total(), 0);
}

void TestRemoteControl::clientsUpToTheLimitAreServed()
{
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};

    std::vector<std::unique_ptr<QLocalSocket>> clients;
    for (int index{0}; index < RemoteControl::maximumClients; ++index) {
        clients.push_back(connectTo(socketIn(*m_directory)));
        clients.back()->write("meow\n");
        QCOMPARE(replyFrom(*clients.back()), QByteArray{"ok"});
    }
    QCOMPARE(spies.meow.count(), static_cast<qsizetype>(RemoteControl::maximumClients));
}

void TestRemoteControl::clientPastTheLimitIsRefused()
{
    RemoteControl remote{socketIn(*m_directory)};
    const Spies spies{&remote};

    std::vector<std::unique_ptr<QLocalSocket>> clients;
    for (int index{0}; index < RemoteControl::maximumClients; ++index) {
        clients.push_back(connectTo(socketIn(*m_directory)));
        clients.back()->write("help\n");
        QVERIFY(!replyFrom(*clients.back()).isEmpty());
    }

    const auto extra{connectTo(socketIn(*m_directory))};
    extra->write("meow\n");
    QCOMPARE(replyFrom(*extra), QByteArray{"error: too many connections"});
    QTRY_COMPARE_WITH_TIMEOUT(extra->state(), QLocalSocket::UnconnectedState, 2000);
    QCOMPARE(spies.total(), 0);

    // Once a client leaves, the next one is served.
    clients.front().reset();
    QTest::qWait(100);
    const auto next{connectTo(socketIn(*m_directory))};
    next->write("meow\n");
    QCOMPARE(replyFrom(*next), QByteArray{"ok"});
    QCOMPARE(spies.meow.count(), 1);
}

void TestRemoteControl::peerOfTheSameUserIsAdmitted()
{
    int pair[2]{-1, -1};
    QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
    QVERIFY(RemoteControl::connectedBy(pair[0], ::getuid()));
    QVERIFY(RemoteControl::connectedBy(pair[1], ::getuid()));
    ::close(pair[0]);
    ::close(pair[1]);
}

void TestRemoteControl::peerOfAnotherUserIsRefused()
{
    int pair[2]{-1, -1};
    QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
    QVERIFY(!RemoteControl::connectedBy(pair[0], ::getuid() + 1));
    QVERIFY(!RemoteControl::connectedBy(pair[0], 0) || ::getuid() == 0);
    ::close(pair[0]);
    ::close(pair[1]);

    // Credentials that cannot be read admit nobody: no descriptor, or one
    // that is not a socket.
    QVERIFY(!RemoteControl::connectedBy(-1, ::getuid()));
    int ends[2]{-1, -1};
    QCOMPARE(::pipe(ends), 0);
    QVERIFY(!RemoteControl::connectedBy(ends[0], ::getuid()));
    ::close(ends[0]);
    ::close(ends[1]);
}

void TestRemoteControl::socketFileIsOwnerOnly()
{
    const RemoteControl remote{socketIn(*m_directory)};
    QVERIFY(remote.isListening());
    const QFileDevice::Permissions others{QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                                          QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                          QFileDevice::WriteOther | QFileDevice::ExeOther};
    QCOMPARE(QFile::permissions(socketIn(*m_directory)) & others, QFileDevice::Permissions{});
}

void TestRemoteControl::socketFileGoesWithTheServer()
{
    {
        const RemoteControl remote{socketIn(*m_directory)};
        QVERIFY(QFile::exists(socketIn(*m_directory)));
    }
    QVERIFY(!QFile::exists(socketIn(*m_directory)));
}

void TestRemoteControl::staleSocketFileIsReplaced()
{
    QVERIFY(leaveStaleSocket(socketIn(*m_directory)));

    RemoteControl remote{socketIn(*m_directory)};
    QVERIFY(remote.isListening());
    const Spies spies{&remote};
    const auto client{connectTo(socketIn(*m_directory))};
    client->write("greet\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(spies.greet.count(), 1);
}

void TestRemoteControl::liveServerKeepsItsSocket()
{
    RemoteControl first{socketIn(*m_directory)};
    QVERIFY(first.isListening());
    const Spies spies{&first};

    {
        const RemoteControl second{socketIn(*m_directory)};
        QVERIFY(!second.isListening());
    }

    // The second one gave up without removing the file it never owned.
    QVERIFY(QFile::exists(socketIn(*m_directory)));
    const auto client{connectTo(socketIn(*m_directory))};
    client->write("anim\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(spies.anim.count(), 1);
}

void TestRemoteControl::streamCommandsReachTheStream()
{
    // An encoder that ends at once: the commands are tested, not the stream.
    QSettings{}.setValue(QStringLiteral("Stream/encoder"),
                         QStandardPaths::findExecutable(QStringLiteral("true")));
    FeedStream stream{nullptr};
    RemoteControl remote{socketIn(*m_directory), &stream};
    const Spies spies{&remote};
    const auto client{connectTo(socketIn(*m_directory))};

    client->write("stream to rtsp://kerfur:secret@frigate:8554/kerfur\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(stream.address(), QStringLiteral("rtsp://kerfur:secret@frigate:8554/kerfur"));

    client->write("stream on\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QVERIFY(stream.enabled());

    client->write("stream overlay on\nstream audio off\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QVERIFY(stream.overlay());
    QVERIFY(!stream.audio());

    client->write("stream\n");
    const QStringList status{repliesFrom(*client)};
    QCOMPARE(status.last(), QStringLiteral("ok"));
    QVERIFY(status.first().startsWith(QStringLiteral("stream: ")));
    const QString all{status.join(u'\n')};
    QVERIFY(all.contains(QStringLiteral("frigate:8554/kerfur")));
    QVERIFY(!all.contains(QStringLiteral("secret")));

    client->write("stream off\n");
    QCOMPARE(replyFrom(*client), QByteArray{"ok"});
    QVERIFY(!stream.enabled());
    QTRY_COMPARE(stream.state(), FeedStream::State::Off);
    QCOMPARE(spies.total(), 0);
}

void TestRemoteControl::streamOnIsRefusedWhenItCannotStart()
{
    QSettings{}.setValue(QStringLiteral("Stream/encoder"),
                         QStandardPaths::findExecutable(QStringLiteral("true")));
    FeedStream stream{nullptr};
    RemoteControl remote{socketIn(*m_directory), &stream};
    const auto client{connectTo(socketIn(*m_directory))};

    // No address yet.
    client->write("stream on\n");
    QVERIFY(replyFrom(*client).startsWith("error: "));
    QVERIFY(!stream.enabled());

    // An address, and no encoder.
    stream.setAddress(QStringLiteral("rtsp://frigate:8554/kerfur"));
    QSettings{}.setValue(QStringLiteral("Stream/encoder"), m_directory->filePath(QStringLiteral("none")));
    client->write("stream on\n");
    QVERIFY(replyFrom(*client).startsWith("error: "));
    QVERIFY(!stream.enabled());
    QCOMPARE(client->state(), QLocalSocket::ConnectedState);
}

void TestRemoteControl::streamCommandsAreRefusedWithoutAStream()
{
    RemoteControl remote{socketIn(*m_directory)};
    const auto client{connectTo(socketIn(*m_directory))};
    for (const char *line : {"stream\n", "stream on\n", "stream to rtsp://frigate/kerfur\n"}) {
        client->write(line);
        QVERIFY2(replyFrom(*client).startsWith("error: "), line);
    }
}

void TestRemoteControl::clientReportsEachOutcome()
{
    const QString path{socketIn(*m_directory)};
    QCOMPARE(RemoteControl::send({QStringLiteral("meow")}, path), RemoteControl::clientUnreachable);
    QCOMPARE(RemoteControl::send({QStringLiteral("meow")}, QString{}),
             RemoteControl::clientUnreachable);

    // The client blocks, so the server answers from a thread of its own.
    QThread thread;
    thread.start();
    QObject anchor;
    anchor.moveToThread(&thread);
    RemoteControl *remote{nullptr};
    QMetaObject::invokeMethod(
        &anchor, [&]() { remote = new RemoteControl{path}; }, Qt::BlockingQueuedConnection);
    QVERIFY(remote != nullptr);
    QVERIFY(remote->isListening());
    QSignalSpy winks{remote, &RemoteControl::winkRequested};

    QCOMPARE(RemoteControl::send({QStringLiteral("wink"), QStringLiteral("3")}, path),
             RemoteControl::clientDone);
    QCOMPARE(RemoteControl::send({}, path), RemoteControl::clientDone);
    QCOMPARE(RemoteControl::send({QStringLiteral("purr")}, path), RemoteControl::clientRefused);
    QCOMPARE(RemoteControl::send({QString{RemoteControl::maximumLineBytes, u'x'}}, path),
             RemoteControl::clientRefused);

    QMetaObject::invokeMethod(&anchor, [&]() { delete remote; }, Qt::BlockingQueuedConnection);
    thread.quit();
    QVERIFY(thread.wait(2000));

    QCOMPARE(winks.count(), 1);
    QCOMPARE(winks.first().first().toDouble(), 3.0);
}

void TestRemoteControl::clientRefusesAMultiLineCommand()
{
    // Refused before any connection: no server listens here, so reaching
    // for one would report it unreachable instead.
    const QString path{socketIn(*m_directory)};
    QCOMPARE(RemoteControl::send({QStringLiteral("meow\nangry")}, path),
             RemoteControl::clientRefused);
    QCOMPARE(RemoteControl::send({QStringLiteral("meow\rangry")}, path),
             RemoteControl::clientRefused);
}

QTEST_GUILESS_MAIN(TestRemoteControl)
#include "tst_remotecontrol.moc"
