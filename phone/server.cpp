// BRIΔGE TCP server: authentication and command dispatch.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
//
// Wire format: one request per line, fields separated by TAB. The answer is any
// number of "= data" lines followed by exactly one "OK ..." or "ERR ..." line.
#include "server.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QNetworkInterface>

#include <e32math.h>

namespace {
const int MaxClients = 6;
const int MaxStrangersPerPeer = 2;    // connections that have not logged in yet
const int MaxLine = 512 * 1024;        // a 256 KB chunk in base64 fits
const int MaxLineBeforeAuth = 256;
const int MaxChunk = 256 * 1024;
const int AuthSeconds = 15;
const int MaxFailures = 5;
const int LockSeconds = 60;
const int MinPassword = 10;
const int IdleSeconds = 600;           // a silent logged-in client is dropped
const qint64 MaxUnsent = 512 * 1024;   // stop reading requests until the client catches up
const char *const PasswordFile = "C:/private/e0d8b21d/password";

QByteArray hmacSha1(QByteArray key, const QByteArray &message)
{
    if (key.size() > 64)
        key = QCryptographicHash::hash(key, QCryptographicHash::Sha1);
    key = key.leftJustified(64, '\0');
    QByteArray inner(64, '\0'), outer(64, '\0');
    for (int i = 0; i < 64; ++i) {
        inner[i] = key.at(i) ^ 0x36;
        outer[i] = key.at(i) ^ 0x5c;
    }
    const QByteArray first = QCryptographicHash::hash(inner + message, QCryptographicHash::Sha1);
    return QCryptographicHash::hash(outer + first, QCryptographicHash::Sha1);
}

bool sameSecret(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    int diff = 0;
    for (int i = 0; i < a.size(); ++i)
        diff |= a.at(i) ^ b.at(i);
    return diff == 0;
}

// Loopback, or a private address on the same subnet as one of our interfaces.
// The subnet test keeps out other subscribers of a mobile operator that hands
// out 10.x addresses with a wide or point-to-point mask.
bool isLocalPeer(const QHostAddress &address)
{
    const quint32 ip = address.toIPv4Address();
    if ((ip >> 24) == 127)
        return true;
    if ((ip >> 24) != 10 && (ip >> 16) != 0xC0A8 && (ip >> 20) != 0xAC1 && (ip >> 16) != 0xA9FE)
        return false;
    foreach (const QNetworkInterface &interface, QNetworkInterface::allInterfaces()) {
        foreach (const QNetworkAddressEntry &entry, interface.addressEntries()) {
            const quint32 own = entry.ip().toIPv4Address();
            const quint32 mask = entry.netmask().toIPv4Address();
            if ((mask >> 16) == 0xFFFF && mask != 0xFFFFFFFF && (own & mask) == (ip & mask))
                return true;
        }
    }
    return false;
}

QByteArray ok(const QByteArray &text = QByteArray()) { return text.isEmpty() ? QByteArray("OK\n") : "OK " + text + "\n"; }
QByteArray err(const QString &text) { return "ERR " + text.toUtf8() + "\n"; }
QString path(const QByteArray &field) { return QDir::fromNativeSeparators(QString::fromUtf8(field)); }

QByteArray listDirectory(const QString &name)
{
    QDir dir(name);
    if (!dir.exists())
        return err("no such folder");
    const QFileInfoList entries = dir.entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    QByteArray out;
    foreach (const QFileInfo &entry, entries) {
        out += entry.isDir() ? QByteArray("= D 0 ") : "= F " + QByteArray::number(entry.size()) + " ";
        out += entry.fileName().toUtf8() + "\n";
    }
    return out + ok(QByteArray::number(entries.size()));
}

QByteArray readChunk(const QString &name, qint64 offset, int length)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly))
        return err("cannot open: " + file.errorString());
    if (offset < 0 || offset > file.size() || length < 0 || length > MaxChunk)
        return err("bad offset or length");
    if (!file.seek(offset))
        return err("seek failed: " + file.errorString());
    const QByteArray data = file.read(length);
    if (file.error() != QFile::NoError)
        return err("read failed: " + file.errorString());
    return ok(QByteArray::number(file.size()) + " " + data.toBase64());
}

// Writes data at offset; the file ends right after it. Offset 0 creates the file.
QByteArray writeChunk(const QString &name, qint64 offset, const QByteArray &data)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadWrite))
        return err("cannot write: " + file.errorString());
    if (offset < 0 || offset > file.size())
        return err("offset is past the end of the file");
    if (!file.resize(offset) || !file.seek(offset) || file.write(data) != data.size() || !file.flush())
        return err("write failed: " + file.errorString());
    return ok(QByteArray::number(file.size()));
}
} // namespace

Server::Server() : m_job(0), m_jobOwner(0), m_keepAwake(true), m_stopped(false)
{
    connect(&m_server, SIGNAL(newConnection()), this, SLOT(onConnection()));
    connect(&m_housekeeping, SIGNAL(timeout()), this, SLOT(onHousekeeping()));
}

// The sockets are children of m_server and would report "disconnected" after
// m_clients is gone, so cut them loose first.
Server::~Server()
{
    foreach (QTcpSocket *socket, m_server.findChildren<QTcpSocket *>()) {
        socket->disconnect(this);
        socket->abort();
    }
    if (m_job)
        m_job->wait();
}

Server::State Server::state() const
{
    if (m_password.isEmpty())
        return Off;
    if (m_stopped)
        return Stopped;
    if (!m_server.isListening())
        return Failed;
    return m_address.isEmpty() ? NoNetwork : Open;
}

// Only an address a client could be accepted on: the same rule as isLocalPeer,
// so a mobile data address is never shown.
void Server::findAddress()
{
    m_address.clear();
    foreach (const QHostAddress &address, QNetworkInterface::allAddresses()) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && (address.toIPv4Address() >> 24) != 127
                && isLocalPeer(address)) {
            m_address = address.toString();
            return;
        }
    }
}

QStringList Server::clients() const
{
    QStringList list;
    for (QHash<QTcpSocket *, Client>::const_iterator i = m_clients.constBegin(); i != m_clients.constEnd(); ++i) {
        if (i.value().authed)
            list << i.key()->peerAddress().toString();
    }
    return list;
}

void Server::start()
{
    loadPassword();
    listen();
    m_housekeeping.start(10000);
    findAddress();
    emit changed();
}

// Without a password only the phone itself can connect, and nobody can log in.
void Server::listen()
{
    m_server.close();
    if (m_stopped) {
        emit message("Stopped: the port is closed.");
        return;
    }
    const bool open = !m_password.isEmpty();
    if (!m_server.listen(open ? QHostAddress::Any : QHostAddress::LocalHost, BRI4GE_PORT)) {
        emit message("Cannot listen: " + m_server.errorString());
        return;
    }
    emit message(QString("BRIΔGE %1").arg(BRI4GE_VERSION));
    if (!open) {
        emit message("Wi-Fi access is OFF. Press Password to set one.");
        return;
    }
    foreach (const QHostAddress &address, QNetworkInterface::allAddresses()) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && (address.toIPv4Address() >> 24) != 127
                && isLocalPeer(address))
            emit message(QString("Connect to %1:%2").arg(address.toString()).arg(BRI4GE_PORT));
    }
}

void Server::loadPassword()
{
    QFile file(PasswordFile);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray password = file.readAll();
    if (password.size() >= MinPassword)
        m_password = password;
}

// Written to a temporary file first, so a full disk cannot leave half a password.
bool Server::savePassword(const QByteArray &password)
{
    const QString temporary = QString(PasswordFile) + ".new";
    QDir().mkpath(QFileInfo(PasswordFile).absolutePath());
    QFile file(temporary);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(password) != password.size()
            || !file.flush()) {
        file.remove();
        emit message("Cannot save the password: " + file.errorString());
        return false;
    }
    file.close();
    QFile::remove(PasswordFile);
    if (!file.rename(PasswordFile)) {
        file.remove();
        emit message("Cannot save the password: " + file.errorString());
        return false;
    }
    m_password = password;
    return true;
}

// An empty password switches Wi-Fi access off.
void Server::askPassword()
{
    bool accepted = false;
    const QString text = QInputDialog::getText(0, "BRIΔGE", "New password, 10+ (empty: off)",
                                               QLineEdit::Normal, QString(), &accepted);
    if (!accepted)
        return;
    const QByteArray password = text.trimmed().toUtf8();
    if (password.isEmpty()) {
        QFile::remove(PasswordFile);
        m_password.clear();
        releaseWlan();          // nothing to stay awake for
    } else if (password.size() < MinPassword) {
        emit message("Password not changed: need 10 characters or more.");
        return;
    } else if (!savePassword(password)) {
        return;
    }
    foreach (QTcpSocket *socket, m_clients.keys())
        socket->abort();
    listen();
    findAddress();
    emit changed();
}

void Server::startStop()
{
    if (m_password.isEmpty()) {
        emit message("No password set: the network is closed anyway.");
        return;
    }
    m_stopped = !m_stopped;
    if (m_stopped)
        releaseWlan();
    foreach (QTcpSocket *socket, m_clients.keys())
        socket->abort();
    listen();
    findAddress();
    emit changed();
}

void Server::onConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, SIGNAL(disconnected()), this, SLOT(onGone()));
        const quint32 ip = socket->peerAddress().toIPv4Address();
        int strangers = 0;
        foreach (const Client &other, m_clients) {
            if (!other.authed && other.ip == ip)
                ++strangers;
        }
        if (!isLocalPeer(socket->peerAddress()) || m_clients.size() >= MaxClients
                || strangers >= MaxStrangersPerPeer) {
            socket->write(err("refused"));
            socket->disconnectFromHost();
            continue;
        }
        Client client;
        client.ip = ip;
        client.since.start();
        QByteArray seed = QDateTime::currentDateTime().toString("yyyyMMddhhmmsszzz").toAscii();
        for (int i = 0; i < 4; ++i)
            seed += QByteArray::number(uint(Math::Random()));
        seed += QByteArray::number(uint(User::FastCounter()));   // not a CSPRNG
        client.nonce = QCryptographicHash::hash(seed, QCryptographicHash::Sha1).toHex();
        m_clients.insert(socket, client);
        connect(socket, SIGNAL(readyRead()), this, SLOT(onData()));
        connect(socket, SIGNAL(bytesWritten(qint64)), this, SLOT(onData()));
        socket->setReadBufferSize(MaxLine);
        socket->write("BRI4GE " BRI4GE_VERSION " " + client.nonce + "\n");
    }
}

void Server::onData()
{
    pump(static_cast<QTcpSocket *>(sender()));
}

void Server::pump(QTcpSocket *socket)
{
    // abort() and disconnectFromHost() may remove the client, so look it up every round.
    while (m_clients.contains(socket) && socket->state() == QAbstractSocket::ConnectedState) {
        Client &client = m_clients[socket];
        if (client.busy || socket->bytesToWrite() > MaxUnsent)
            return;
        const int limit = client.authed ? MaxLine : MaxLineBeforeAuth;
        int end = client.buffer.indexOf('\n');
        if (end < 0 && client.buffer.size() <= limit && socket->bytesAvailable() > 0) {
            client.buffer += socket->read(limit + 1 - client.buffer.size());
            end = client.buffer.indexOf('\n');
        }
        if (end > limit || (end < 0 && client.buffer.size() > limit)) {
            socket->write(err("line too long"));
            socket->disconnectFromHost();
            return;
        }
        if (end < 0)
            return;
        QByteArray line = client.buffer.left(end);
        client.buffer.remove(0, end + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        const QList<QByteArray> args = line.split('\t');
        if (client.authed) {
            client.since.start();
            execute(socket, args);
        } else if (args.size() == 1 && args.at(0) == "ping") {
            socket->write(ok("bri4ge " BRI4GE_VERSION));
        } else if (args.size() == 2 && args.at(0) == "auth") {
            authenticate(socket, args.at(1));
        } else {
            socket->write(err("log in first"));
            socket->disconnectFromHost();
            return;
        }
    }
}

void Server::authenticate(QTcpSocket *socket, const QByteArray &answer)
{
    Client &client = m_clients[socket];
    const quint32 ip = client.ip;
    if (m_failures.value(ip) >= MaxFailures) {
        if (m_lockedSince.value(ip).elapsed() < LockSeconds * 1000) {
            socket->write(err("too many wrong passwords, wait a minute"));
            socket->disconnectFromHost();
            return;
        }
        m_failures.remove(ip);
    }
    if (!m_password.isEmpty() && sameSecret(answer.toLower(), hmacSha1(m_password, client.nonce).toHex())) {
        client.authed = true;
        client.since.start();
        m_failures.remove(ip);
        socket->write(ok());
        emit linked(socket->peerAddress().toString());
        emit changed();
        return;
    }
    ++m_failures[ip];
    m_lockedSince[ip].start();
    emit message("Wrong password from " + socket->peerAddress().toString());
    socket->write(err("wrong password"));
    socket->disconnectFromHost();
}

void Server::execute(QTcpSocket *socket, const QList<QByteArray> &args)
{
    const QByteArray cmd = args.at(0);
    const int n = args.size() - 1;
    QByteArray reply;

    // Every numeric argument must really be a number.
    const int firstNumber = (cmd == "read" || cmd == "write" || cmd == "key") ? 2 : 1;
    const int lastNumber = cmd == "read" ? 3 : (cmd == "write" || cmd == "key") ? 2
        : cmd == "tap" ? 2 : cmd == "swipe" ? 5 : 0;
    for (int i = firstNumber; i <= qMin(n, lastNumber); ++i) {
        bool number = false;
        args.at(i).toLongLong(&number);
        if (!number) {
            socket->write(err("not a number"));
            return;
        }
    }

    if (cmd != "ping") {
        // Never the data itself: only the file name or the short numeric arguments.
        QStringList detail;
        for (int i = 1; i <= n && !(cmd == "write" && i > 1) && !(cmd == "read" && i > 1); ++i)
            detail << QString::fromUtf8(args.at(i).left(200));
        emit activity(QString::fromLatin1(cmd.left(16)), detail.join(" "));
    }

    if (cmd == "ping" && n == 0)
        reply = ok("bri4ge " BRI4GE_VERSION);
    else if (cmd == "info" && n == 0)
        reply = deviceInfo();
    else if (cmd == "ls" && n == 1)
        reply = listDirectory(path(args.at(1)));
    else if (cmd == "read" && n == 3)
        reply = readChunk(path(args.at(1)), args.at(2).toLongLong(), args.at(3).toInt());
    else if (cmd == "write" && n == 3)
        reply = writeChunk(path(args.at(1)), args.at(2).toLongLong(), QByteArray::fromBase64(args.at(3)));
    else if (cmd == "rm" && n == 1)
        reply = QFile::remove(path(args.at(1))) ? ok() : err("cannot delete");
    else if (cmd == "mkdir" && n == 1)
        reply = QDir().mkpath(path(args.at(1))) ? ok() : err("cannot create folder");
    else if (cmd == "apps" && n == 0)
        reply = listApps();
    else if (cmd == "launch" && n == 1)
        reply = launchApp(args.at(1));
    else if (cmd == "ps" && n == 0)
        reply = listProcesses();
    else if (cmd == "kill" && n == 1)
        reply = killProcess(args.at(1));
    else if (cmd == "key" && (n == 1 || n == 2))
        reply = pressKey(args.at(1), n == 2 ? args.at(2).toInt() : 80);
    else if (cmd == "tap" && n == 2)
        reply = swipe(args.at(1).toInt(), args.at(2).toInt(), args.at(1).toInt(), args.at(2).toInt(), 80);
    else if (cmd == "swipe" && n == 5)
        reply = swipe(args.at(1).toInt(), args.at(2).toInt(), args.at(3).toInt(), args.at(4).toInt(), args.at(5).toInt());
    else if (cmd == "shot" && n == 0)
        reply = screenshot();
    else if (cmd == "awake" && n == 1 && (args.at(1) == "on" || args.at(1) == "off")) {
        m_keepAwake = args.at(1) == "on";
        if (!m_keepAwake)
            releaseWlan();
        reply = ok(args.at(1));
    } else if ((cmd == "install" || cmd == "uninstall") && n == 1) {
        if (m_job) {
            reply = err("another install is running");
        } else {
            m_job = new InstallerJob(cmd == "install", QString::fromUtf8(args.at(1)));
            m_jobOwner = socket;
            m_jobName = QString::fromLatin1(cmd) + " " + QFileInfo(path(args.at(1))).fileName();
            m_clients[socket].busy = true;
            connect(m_job, SIGNAL(finished()), this, SLOT(onJobDone()));
            m_job->start();
            return;
        }
    } else {
        reply = err("unknown command or wrong number of arguments");
    }
    socket->write(reply);
    if (cmd != "ping")
        emit result(!reply.startsWith("ERR "));
}

void Server::onJobDone()
{
    InstallerJob *job = m_job;
    QTcpSocket *owner = m_jobOwner;
    m_job = 0;
    m_jobOwner = 0;
    // Its own line: other commands may have been logged while it ran.
    const bool failed = job->reply.startsWith("ERR ");
    emit message(m_jobName + (failed ? " ERR" : " OK"));
    if (failed)
        emit message(QString::fromUtf8(job->reply).trimmed());
    if (owner && m_clients.contains(owner)) {
        owner->write(job->reply);
        m_clients[owner].busy = false;
        pump(owner);
    }
    job->wait();
    job->deleteLater();
}

void Server::onGone()
{
    QTcpSocket *socket = static_cast<QTcpSocket *>(sender());
    m_clients.remove(socket);
    if (socket == m_jobOwner)
        m_jobOwner = 0;
    socket->deleteLater();
    emit changed();
}

// Every 10 s: drop strangers and silent clients, keep the screen and Wi-Fi up.
void Server::onHousekeeping()
{
    foreach (QTcpSocket *socket, m_clients.keys()) {
        if (!m_clients.contains(socket) || m_clients[socket].busy)
            continue;
        const int limit = m_clients[socket].authed ? IdleSeconds : AuthSeconds;
        if (m_clients[socket].since.elapsed() > limit * 1000)
            socket->abort();
    }
    if (m_keepAwake && !m_stopped && !m_password.isEmpty()) {
        keepAwake();
        const QString note = holdWlan();
        if (!note.isEmpty())
            emit message(note);
    }
    if (!m_stopped && !m_server.isListening())
        listen();
    findAddress();
    emit changed();      // the Wi-Fi address may have changed
}
