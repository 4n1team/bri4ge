// BRIΔGE screen: status, log and a few buttons.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#include "screen.h"

#include <QApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "device.h"
#include "server.h"

Screen::Screen(Server *server)
    : m_server(server), m_status(new QLabel), m_log(new QPlainTextEdit)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    m_status->setAlignment(Qt::AlignCenter);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(200);
    layout->addWidget(m_log, 1);

    QPushButton *password = new QPushButton("Password");
    QPushButton *onOff = new QPushButton("Start / Stop");
    QPushButton *hide = new QPushButton("Hide");
    QPushButton *quit = new QPushButton("Exit");
    connect(password, SIGNAL(clicked()), server, SLOT(askPassword()));
    connect(onOff, SIGNAL(clicked()), server, SLOT(startStop()));
    connect(hide, SIGNAL(clicked()), SLOT(onHide()));
    connect(quit, SIGNAL(clicked()), qApp, SLOT(quit()));
    layout->addWidget(password);
    layout->addWidget(onOff);
    layout->addWidget(hide);
    layout->addWidget(quit);

    connect(server, SIGNAL(message(QString)), m_log, SLOT(appendPlainText(QString)));
    connect(server, SIGNAL(activity(QString,QString)), SLOT(onActivity(QString,QString)));
    connect(server, SIGNAL(result(bool)), SLOT(onResult(bool)));
    connect(server, SIGNAL(changed()), SLOT(onChanged()));
    onChanged();
}

void Screen::onHide()
{
    sendToBackground();
}

void Screen::onActivity(const QString &verb, const QString &detail)
{
    m_log->appendPlainText(verb + " " + detail);
}

void Screen::onResult(bool ok)
{
    if (!ok)
        m_log->appendPlainText("failed");
}

void Screen::onChanged()
{
    QString text;
    switch (m_server->state()) {
    case Server::Off:       text = "Closed: set a password"; break;
    case Server::Stopped:   text = "Closed: stopped by you"; break;
    case Server::NoNetwork: text = "No Wi-Fi address"; break;
    case Server::Failed:    text = "Cannot listen"; break;
    case Server::Open:      text = "Open\n" + m_server->address() + " port " + QString::number(BRI4GE_PORT); break;
    }
    m_status->setText("BRI" "\xCE\x94" "GE " BRI4GE_VERSION "\n" + text);
}
