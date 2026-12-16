// BRIΔGE screen: status, log and a few buttons.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#ifndef BRI4GE_SCREEN_H
#define BRI4GE_SCREEN_H

#include <QWidget>

class QLabel;
class QPlainTextEdit;
class Server;

class Screen : public QWidget
{
    Q_OBJECT
public:
    explicit Screen(Server *server);

private slots:
    void onHide();
    void onActivity(const QString &verb, const QString &detail);
    void onResult(bool ok);
    void onChanged();

private:
    Server *m_server;
    QLabel *m_status;
    QPlainTextEdit *m_log;
};

#endif
