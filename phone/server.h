// BRIΔGE TCP server: authentication and command dispatch.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#ifndef BRI4GE_SERVER_H
#define BRI4GE_SERVER_H

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTime>
#include <QTimer>

#include "device.h"

#define BRI4GE_VERSION "1.1"
#define BRI4GE_PORT 7788

struct Client
{
    Client() : authed(false), busy(false), ip(0) {}
    QByteArray buffer;
    QByteArray nonce;
    bool authed;
    bool busy;          // waiting for an install or uninstall to finish
    quint32 ip;
    QTime since;        // connected, or last request once logged in
};

class Server : public QObject
{
    Q_OBJECT
public:
    Server();
    ~Server();
    void start();

    enum State { Off, Stopped, NoNetwork, Failed, Open };
    State state() const;
    QString address() const { return m_address; }  // LAN IPv4, or empty
    QStringList clients() const;    // logged-in addresses; used by the skin

public slots:
    void askPassword();
    void startStop();               // the owner closes or reopens the port

signals:
    void message(const QString &text);
    void changed();                 // state, address or clients
    void activity(const QString &verb, const QString &detail);
    void result(bool ok);           // of the last activity
    void linked(const QString &address);    // a client has logged in; used by the skin

private slots:
    void onConnection();
    void onData();
    void onGone();
    void onHousekeeping();
    void onJobDone();

private:
    void listen();
    void findAddress();
    void loadPassword();
    bool savePassword(const QByteArray &password);
    void pump(QTcpSocket *socket);
    void execute(QTcpSocket *socket, const QList<QByteArray> &args);
    void authenticate(QTcpSocket *socket, const QByteArray &answer);

    QTcpServer m_server;
    QHash<QTcpSocket *, Client> m_clients;
    QByteArray m_password;
    QString m_address;
    QTimer m_housekeeping;
    InstallerJob *m_job;
    QTcpSocket *m_jobOwner;
    QString m_jobName;               // "install name.sis", for the log
    QHash<quint32, int> m_failures;      // wrong passwords per peer address
    QHash<quint32, QTime> m_lockedSince;
    bool m_keepAwake;
    bool m_stopped;
};

#endif
