// BRIΔGE - remote control of a Symbian phone for developers.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#include <QApplication>
#include <QTextCodec>

#include "screen.h"
#include "server.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QTextCodec::setCodecForCStrings(QTextCodec::codecForName("UTF-8"));
    Server server;
    Screen screen(&server);
    screen.showFullScreen();
    server.start();
    return app.exec();
}
