// BRIΔGE: everything that touches the Symbian platform.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#ifndef BRI4GE_DEVICE_H
#define BRI4GE_DEVICE_H

#include <QByteArray>
#include <QString>
#include <QThread>

// Each function returns a complete protocol answer ("= ..." lines and OK / ERR).
QByteArray deviceInfo();
QByteArray listApps();
QByteArray launchApp(const QByteArray &uid);
QByteArray listProcesses();
QByteArray killProcess(const QByteArray &pid);
QByteArray pressKey(const QByteArray &key, int holdMs);
QByteArray swipe(int x1, int y1, int x2, int y2, int ms);
QByteArray screenshot();

void keepAwake();
// Returns an empty string, or a note for the log.
QString holdWlan();
void releaseWlan();
void vibrate();               // a short tick under the finger; silent
void sendToBackground();      // behind the other applications, still serving

// Silent install / uninstall blocks for a long time, so it has its own thread.
class InstallerJob : public QThread
{
public:
    InstallerJob(bool install, const QString &target) : m_install(install), m_target(target) {}
    QByteArray reply;       // read it only after finished()
protected:
    void run();
private:
    const bool m_install;
    const QString m_target; // SIS path, or package UID in hex
};

#endif
