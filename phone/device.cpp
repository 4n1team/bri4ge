// BRIΔGE: everything that touches the Symbian platform.
// Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
#include "device.h"

#include <QBuffer>
#include <QImage>

#include <e32base.h>
#include <e32property.h>
#include <f32file.h>
#include <fbs.h>
#include <hal.h>
#include <w32std.h>
#include <coemain.h>
#include <apgcli.h>
#include <apacmdln.h>
#include <es_sock.h>
#include <es_enum.h>
#include <nifman.h>
#include <swi/sisregistrysession.h>
#include <swi/sisregistryentry.h>
#include <SWInstApi.h>
#include <SWInstDefs.h>
#include <hwrmvibra.h>

namespace {
const TUint32 OwnUid = 0xE0D8B21D;
const int InstallerSeconds = 280;

QByteArray ok(const QByteArray &text = QByteArray()) { return text.isEmpty() ? QByteArray("OK\n") : "OK " + text + "\n"; }
QByteArray err(const char *what) { return QByteArray("ERR ") + what + "\n"; }
QByteArray err(const char *what, int code) { return QByteArray("ERR ") + what + " (" + QByteArray::number(code) + ")\n"; }

QString toQString(const TDesC &text) { return QString(reinterpret_cast<const QChar *>(text.Ptr()), text.Length()); }
TPtrC toDesc(const QString &text) { return TPtrC(reinterpret_cast<const TUint16 *>(text.utf16()), text.length()); }
QByteArray utf8(const TDesC &text) { return toQString(text).simplified().toUtf8(); }
QByteArray hex(TUint32 value) { return "0x" + QByteArray::number(uint(value), 16).rightJustified(8, '0'); }

bool parseUid(const QByteArray &text, TUint32 *uid)
{
    bool good = false;
    *uid = text.toUInt(&good, 16);      // accepts an optional 0x prefix
    return good;
}

struct KeyName { const char *name; int scan; };
const KeyName Keys[] = {
    { "up", EStdKeyUpArrow }, { "down", EStdKeyDownArrow },
    { "left", EStdKeyLeftArrow }, { "right", EStdKeyRightArrow },
    { "ok", EStdKeyDevice3 }, { "lsk", EStdKeyDevice0 }, { "rsk", EStdKeyDevice1 },
    { "menu", EStdKeyApplication0 }, { "call", EStdKeyYes }, { "end", EStdKeyNo },
    { "enter", EStdKeyEnter }, { "back", EStdKeyBackspace },
    { "volup", EStdKeyIncVolume }, { "voldown", EStdKeyDecVolume }
};

void sendEvent(const TRawEvent &event)
{
    RWsSession &ws = CCoeEnv::Static()->WsSession();
    ws.SimulateRawEvent(event);
    ws.Flush();
}

void sendPointer(TRawEvent::TType type, int x, int y)
{
    TRawEvent event;
    event.Set(type, x, y);
    sendEvent(event);
}

void sendKey(TRawEvent::TType type, int scan)
{
    TRawEvent event;
    event.Set(type, scan);
    sendEvent(event);
}

QByteArray driveLines()
{
    QByteArray out;
    RFs fs;
    if (fs.Connect() != KErrNone)
        return out;
    for (int drive = EDriveC; drive <= EDriveH; ++drive) {
        TVolumeInfo volume;
        if (fs.Volume(volume, drive) == KErrNone) {
            out += QByteArray("= drive ") + char('A' + drive) + " free "
                 + QByteArray::number(qlonglong(volume.iFree / 1024)) + " KB of "
                 + QByteArray::number(qlonglong(volume.iSize / 1024)) + " KB\n";
        }
    }
    fs.Close();
    return out;
}

void appendAppsL(RApaLsSession &session, QByteArray &out, int &count)
{
    User::LeaveIfError(session.GetAllApps());
    TApaAppInfo app;
    TInt error = session.GetNextApp(app);
    while (error == KErrNone) {
        out += "= " + hex(app.iUid.iUid) + " " + utf8(app.iCaption) + " | " + utf8(app.iFullName) + "\n";
        ++count;
        error = session.GetNextApp(app);
    }
    if (error != RApaLsSession::ENoMoreAppsInList)
        User::Leave(error);
}

void launchL(RApaLsSession &session, const TDesC &executable)
{
    CApaCommandLine *line = CApaCommandLine::NewLC();
    line->SetExecutableNameL(executable);
    line->SetCommandL(EApaCommandRun);
    User::LeaveIfError(session.StartApp(*line));
    CleanupStack::PopAndDestroy(line);
}

TInt waitForInstaller(TRequestStatus &status, SwiUI::RSWInstSilentLauncher &launcher, TInt cancelCode)
{
    RTimer timer;
    const TInt error = timer.CreateLocal();
    if (error != KErrNone) {
        launcher.CancelAsyncRequest(cancelCode);
        User::WaitForRequest(status);
        return error;
    }
    TRequestStatus timeout;
    timer.After(timeout, InstallerSeconds * 1000000);
    User::WaitForRequest(status, timeout);
    TInt result;
    if (status.Int() == KRequestPending) {
        launcher.CancelAsyncRequest(cancelCode);
        User::WaitForRequest(status);
        User::WaitForRequest(timeout);
        result = KErrTimedOut;
    } else {
        result = status.Int();
        timer.Cancel();
        User::WaitForRequest(timeout);
    }
    timer.Close();
    return result;
}

QByteArray install(const QString &target)
{
    const QString path = QString(target).replace('/', '\\');
    if (path.size() < 4 || path.size() > KMaxFileName || path.at(1) != ':')
        return err("install needs a full path, for example E:/x.sis");
    SwiUI::RSWInstSilentLauncher launcher;
    const TInt error = launcher.Connect();
    if (error != KErrNone)
        return err("installer not available", error);
    SwiUI::TInstallOptionsPckg options;
    options().iUpgrade = SwiUI::EPolicyAllowed;
    options().iOptionalItems = SwiUI::EPolicyAllowed;
    options().iOCSP = SwiUI::EPolicyNotAllowed;
    options().iIgnoreOCSPWarnings = SwiUI::EPolicyAllowed;
    options().iUntrusted = SwiUI::EPolicyAllowed;      // self-signed packages
    options().iPackageInfo = SwiUI::EPolicyAllowed;
    options().iCapabilities = SwiUI::EPolicyAllowed;
    options().iKillApp = SwiUI::EPolicyAllowed;
    options().iOverwrite = SwiUI::EPolicyAllowed;
    options().iDownload = SwiUI::EPolicyNotAllowed;
    options().iUpgradeData = SwiUI::EPolicyAllowed;
    options().iDrive = 'C';                            // packages that name a drive keep it
    options().iLang = User::Language();
    options().iUsePhoneLang = ETrue;
    const TFileName file(toDesc(path));
    TRequestStatus status;
    launcher.SilentInstall(status, file, options);
    const TInt result = waitForInstaller(status, launcher, SwiUI::ERequestSilentInstall);
    launcher.Close();
    return result == KErrNone ? ok("installed") : err("install failed", result);
}

// Only packages the user may remove by hand.
void checkRemovableL(Swi::RSisRegistrySession &registry, TUid uid)
{
    Swi::RSisRegistryEntry entry;
    User::LeaveIfError(entry.Open(registry, uid));
    CleanupClosePushL(entry);
    if (entry.IsInRomL() || !entry.RemovableL())
        User::Leave(KErrAccessDenied);
    CleanupStack::PopAndDestroy(&entry);
}

QByteArray uninstall(const QString &target)
{
    TUint32 value;
    if (!parseUid(target.toAscii(), &value))
        return err("uninstall needs a package UID in hex");
    if (value == OwnUid)
        return err("refusing to remove BRIΔGE itself");
    const TUid uid = TUid::Uid(value);
    Swi::RSisRegistrySession registry;
    TInt error = registry.Connect();
    if (error != KErrNone)
        return err("package registry", error);
    TRAP(error, checkRemovableL(registry, uid));
    registry.Close();
    if (error != KErrNone)
        return err("not an installed, removable package", error);
    SwiUI::RSWInstSilentLauncher launcher;
    error = launcher.Connect();
    if (error != KErrNone)
        return err("installer not available", error);
    SwiUI::TUninstallOptionsPckg options;
    options().iKillApp = SwiUI::EPolicyAllowed;
    options().iBreakDependency = SwiUI::EPolicyNotAllowed;
    TRequestStatus status;
    launcher.SilentUninstall(status, uid, options, SwiUI::KSisxMimeType);
    const TInt result = waitForInstaller(status, launcher, SwiUI::ERequestSilentUninstall);
    launcher.Close();
    return result == KErrNone ? ok("uninstalled") : err("uninstall failed", result);
}
} // namespace

QByteArray deviceInfo()
{
    QByteArray out;
    TInt value = 0;
    if (HAL::Get(HAL::EMachineUid, value) == KErrNone)
        out += "= machine " + hex(value) + "\n";
    if (HAL::Get(HAL::EMemoryRAMFree, value) == KErrNone)
        out += "= ram_free " + QByteArray::number(value / 1024) + " KB\n";
    // Public HWRM Publish & Subscribe key: battery level 0..7.
    const TUid hwrm = { 0x10205041 };
    if (RProperty::Get(hwrm, 0x00000001, value) == KErrNone)
        out += "= battery " + QByteArray::number(value) + "/7\n";
    const TSize screen = CCoeEnv::Static()->ScreenDevice()->SizeInPixels();
    out += "= screen " + QByteArray::number(screen.iWidth) + "x" + QByteArray::number(screen.iHeight) + "\n";
    return out + driveLines() + ok();
}

QByteArray listApps()
{
    RApaLsSession session;
    TInt error = session.Connect();
    if (error != KErrNone)
        return err("application list", error);
    QByteArray out;
    int count = 0;
    TRAP(error, appendAppsL(session, out, count));
    session.Close();
    return error == KErrNone ? out + ok(QByteArray::number(count)) : err("application list not ready, try again", error);
}

QByteArray launchApp(const QByteArray &text)
{
    TUint32 uid;
    if (!parseUid(text, &uid))
        return err("launch needs an application UID in hex");
    RApaLsSession session;
    TInt error = session.Connect();
    if (error != KErrNone)
        return err("application list", error);
    TApaAppInfo app;
    error = session.GetAppInfo(app, TUid::Uid(uid));
    if (error == KErrNone) {
        TRAP(error, launchL(session, app.iFullName));
        // Some ROM applications are reported with a C: path that does not exist.
        if (error == KErrNotFound) {
            TFileName rom(app.iFullName);
            if (rom.Length() > 0)
                rom[0] = 'Z';
            TRAP(error, launchL(session, rom));
        }
    }
    session.Close();
    return error == KErrNone ? ok() : err("cannot start", error);
}

QByteArray listProcesses()
{
    QByteArray out;
    TFindProcess find;
    TFullName name;
    int count = 0;
    while (find.Next(name) == KErrNone) {
        RProcess process;
        if (process.Open(find) != KErrNone)
            continue;
        if (process.ExitType() == EExitPending) {
            out += "= " + QByteArray::number(qulonglong(process.Id().Id())) + " " + utf8(name) + "\n";
            ++count;
        }
        process.Close();
    }
    return out + ok(QByteArray::number(count));
}

QByteArray killProcess(const QByteArray &text)
{
    bool good = false;
    const qulonglong pid = text.toULongLong(&good);
    if (!good)
        return err("kill needs a process id from ps");
    if (pid == RProcess().Id().Id())
        return err("refusing to kill BRIΔGE itself");
    RProcess process;
    const TInt error = process.Open(TProcessId(pid));
    if (error != KErrNone)
        return err("no such process", error);
    process.Kill(0);
    User::After(200000);
    const bool dead = process.ExitType() != EExitPending;
    process.Close();
    return dead ? ok() : err("the system did not let this process be killed");
}

QByteArray pressKey(const QByteArray &key, int holdMs)
{
    int scan = -1;
    for (unsigned i = 0; i < sizeof(Keys) / sizeof(Keys[0]); ++i) {
        if (key == Keys[i].name)
            scan = Keys[i].scan;
    }
    if (scan < 0) {
        bool good = false;
        scan = key.toInt(&good, 0);     // raw scan code, decimal or 0x..
        if (!good || scan < 0 || scan > 0xffff)
            return err("unknown key");
    }
    sendKey(TRawEvent::EKeyDown, scan);
    User::After(qBound(10, holdMs, 3000) * 1000);
    sendKey(TRawEvent::EKeyUp, scan);
    return ok();
}

QByteArray swipe(int x1, int y1, int x2, int y2, int ms)
{
    ms = qBound(10, ms, 3000);
    const int steps = qMax(1, ms / 20);
    sendPointer(TRawEvent::EButton1Down, x1, y1);
    for (int i = 1; i <= steps; ++i) {
        User::After(ms * 1000 / steps);
        if (x1 != x2 || y1 != y2)
            sendPointer(TRawEvent::EPointerMove, x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps);
    }
    sendPointer(TRawEvent::EButton1Up, x2, y2);
    return ok();
}

QByteArray screenshot()
{
    CWsScreenDevice *screen = CCoeEnv::Static()->ScreenDevice();
    const TSize size = screen->SizeInPixels();
    CFbsBitmap *bitmap = new CFbsBitmap;
    if (!bitmap)
        return err("out of memory");
    TInt error = bitmap->Create(size, EColor16MU);
    if (error == KErrNone)
        error = screen->CopyScreenToBitmap(bitmap);
    QImage image;
    if (error == KErrNone) {
        bitmap->BeginDataAccess();
        image = QImage(reinterpret_cast<const uchar *>(bitmap->DataAddress()), size.iWidth, size.iHeight,
                       CFbsBitmap::ScanLineLength(size.iWidth, EColor16MU), QImage::Format_RGB32).copy();
        bitmap->EndDataAccess(ETrue);
    }
    delete bitmap;
    if (error != KErrNone)
        return err("screen capture", error);
    QByteArray png;
    QBuffer buffer(&png);
    if (image.isNull() || !buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return err("cannot encode the picture");
    return ok(QByteArray::number(png.size()) + " " + png.toBase64());
}

void keepAwake()
{
    User::ResetInactivityTime();
}

namespace {
RSocketServ wlanSockets;
RConnection wlanConnection;
TBuf8<sizeof(TConnectionInfo)> wlanInfo;   // the connection being held
bool wlanHeld = false;

bool isRunning(RConnection &connection, const TDesC8 &wanted)
{
    TUint count = 0;
    if (connection.EnumerateConnections(count) != KErrNone)
        return false;
    for (TUint i = 1; i <= count; ++i) {
        TPckgBuf<TConnectionInfo> info;
        if (connection.GetConnectionInfo(i, info) == KErrNone && info == wanted)
            return true;
    }
    return false;
}

// Attach to the first running LAN-type (WLAN) connection; mobile data is left alone.
TInt attachWlan()
{
    TUint count = 0;
    TInt error = wlanConnection.Open(wlanSockets);
    if (error == KErrNone)
        error = wlanConnection.EnumerateConnections(count);
    if (error != KErrNone)
        return error;
    for (TUint i = 1; i <= count; ++i) {
        TPckgBuf<TConnectionInfo> info;
        if (wlanConnection.GetConnectionInfo(i, info) != KErrNone)
            continue;
        RConnection candidate;
        if (candidate.Open(wlanSockets) != KErrNone)
            continue;
        TBuf<64> service;
        error = candidate.Attach(info, RConnection::EAttachTypeNormal);
        if (error == KErrNone)
            error = candidate.GetDesSetting(_L("IAP\\IAPServiceType"), service);
        candidate.Close();
        if (error == KErrNone && service.CompareF(_L("LANService")) == 0) {
            wlanInfo.Copy(info);
            error = wlanConnection.Attach(info, RConnection::EAttachTypeNormal);
            return error == KErrNone ? wlanConnection.SetOpt(KCOLProvider, KConnDisableTimers, ETrue) : error;
        }
    }
    return KErrNotFound;
}
} // namespace

// The vibra object is kept for the life of the process. If the phone refuses
// (vibration off in the profile), the key press is simply silent.
void vibrate()
{
    static CHWRMVibra *vibra = 0;
    if (!vibra)
        TRAP_IGNORE(vibra = CHWRMVibra::NewL());
    if (vibra)
        TRAP_IGNORE(vibra->StartVibraL(25));
}

void sendToBackground()
{
    CCoeEnv::Static()->RootWin().SetOrdinalPosition(-1);
}

void releaseWlan()
{
    if (!wlanHeld)
        return;
    wlanConnection.SetOpt(KCOLProvider, KConnDisableTimers, EFalse);
    wlanConnection.Close();
    wlanSockets.Close();
    wlanHeld = false;
}

// Symbian drops an idle WLAN link, so switch its idle timers off.
QString holdWlan()
{
    if (wlanHeld) {
        if (isRunning(wlanConnection, wlanInfo))
            return QString();
        releaseWlan();
    }
    TInt error = wlanSockets.Connect();
    if (error != KErrNone)
        return QString("Wi-Fi hold: socket server error %1").arg(error);
    error = attachWlan();
    if (error != KErrNone) {
        wlanConnection.Close();
        wlanSockets.Close();
        return error == KErrNotFound ? QString() : QString("Wi-Fi hold failed: %1").arg(error);
    }
    wlanHeld = true;
    return QString("Wi-Fi idle timers off");
}

void InstallerJob::run()
{
    CTrapCleanup *cleanup = CTrapCleanup::New();
    if (!cleanup) {
        reply = err("out of memory");
        return;
    }
    reply = m_install ? install(m_target) : uninstall(m_target);
    delete cleanup;
}
