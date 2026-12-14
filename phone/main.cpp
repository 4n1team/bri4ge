// BRIΔGE - remote control of a Symbian phone for developers.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#include <QAction>
#include <QApplication>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QTextCodec>

#include "server.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QTextCodec::setCodecForCStrings(QTextCodec::codecForName("UTF-8"));
    QMainWindow window;
    QPlainTextEdit *view = new QPlainTextEdit;
    view->setReadOnly(true);
    view->setMaximumBlockCount(200);
    window.setCentralWidget(view);

    Server server;
    QObject::connect(&server, SIGNAL(message(QString)), view, SLOT(appendPlainText(QString)));

    QAction *password = new QAction("Password", &window);
    password->setSoftKeyRole(QAction::PositiveSoftKey);
    QObject::connect(password, SIGNAL(triggered()), &server, SLOT(askPassword()));
    window.addAction(password);

    QAction *quit = new QAction("Exit", &window);
    quit->setSoftKeyRole(QAction::NegativeSoftKey);
    QObject::connect(quit, SIGNAL(triggered()), &app, SLOT(quit()));
    window.addAction(quit);

    window.showMaximized();
    server.start();
    return app.exec();
}
