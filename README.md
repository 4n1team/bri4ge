# BRIΔGE

![BRIΔGE animation: commands on the computer and the phone screen](https://github.com/4n1team/bri4ge/releases/download/media/bri4ge_demo.gif)

[![Play the video on YouTube](https://github.com/4n1team/bri4ge/releases/download/media/bri4ge_cover.png)](https://youtube.com/shorts/paJxmQiIJNg)

Develop for Symbian on a real phone, from your computer. Install a SIS, press
keys, touch the screen, take screenshots and copy files over Wi-Fi.

```
bri4ge.py install mygame.sis
bri4ge.py apps
bri4ge.py launch 0xE0001234
bri4ge.py tap 180 320
bri4ge.py shot screen.png
```

Two parts:

* `bri4ge_*.sis`: a small app that runs on the phone, from
  [Releases](https://github.com/4n1team/bri4ge/releases/latest).
* `pc/bri4ge.py`: one Python file for Windows, Linux or macOS. Python 3.8+,
  nothing to install.

## Which phones

| Phone | State |
|---|---|
| Nokia 808 PureView, Belle FP2 | tested |
| Other Belle and Anna phones | not tested |
| Symbian^1, S60 | not supported |

**You need a phone with an open installer** (custom firmware, or a RomPatcher
"Open4All / Install Server" patch). BRIΔGE asks for capabilities that a
self-signed app cannot get on a stock phone: `SwEvent`, `ReadDeviceData`,
`TrustedUI`, `PowerMgmt`, `NetworkControl`, `AllFiles`. Without them there would
be no key presses, screenshots or silent installs.

## Set up

1. Download the latest SIS from
   [Releases](https://github.com/4n1team/bri4ge/releases/latest), copy it to the
   phone and install it.
2. Start **BRIΔGE**, press **Password** (**PASS** in the released SIS) and type
   a password of 10 characters or more (an empty one switches network access off
   again). Until you do, the bridge accepts nothing from the network.
3. The phone screen shows its address. On the computer:

```
cd pc
python bri4ge.py setup 192.168.1.50
python bri4ge.py info
```

`setup` asks for the password and stores it, in plain text, in
`~/.bri4ge.json`. You can use the environment variables `BRI4GE_HOST` and
`BRI4GE_PASSWORD` instead.

On Windows, type `py bri4ge.py` if `python` is not found.

## The phone screen

The source here builds a plain screen: the state and address, a log of what the
computer does, and the buttons Password, Start / Stop, Hide and Exit. The
released SIS adds the ΔN1 skin (screen and icon), which is not open source.

## Commands

| Command | What it does |
|---|---|
| `info`, `ping` | battery, free memory, drives, screen size |
| `ls`, `push`, `pull`, `mkdir`, `rm` | files; use paths like `E:/folder/file` |
| `log FILE [-f]` | last 4 KB of a log, `-f` keeps following (not tested yet) |
| `install FILE.sis`, `uninstall UID` | silent install and removal |
| `apps`, `launch UID` | applications |
| `ps`, `kill PID` | processes |
| `key NAME [ms]` | `up down left right ok lsk rsk menu call end enter back volup voldown`, or a scan code |
| `tap X Y`, `swipe X1 Y1 X2 Y2 [ms]` | touch, in screen pixels |
| `shot [FILE.png]` | screenshot |
| `awake on/off` | keep screen and Wi-Fi awake (on by default) |

## For AI-assisted development

BRIΔGE is a plain command line tool, so a coding agent that can run a shell can
use your phone as its test device: build, install, launch, look at the
screenshot, read the log, fix, repeat.

Run `bri4ge.py setup` yourself first, so the password never goes into the chat.
Then give the agent something like this:

```
You can control my Symbian phone with `python /path/to/pc/bri4ge.py`.
Run it with --help to see the commands.
Test loop: install the SIS, find the app UID with `apps`, `launch` it,
`shot screen.png` and look at the picture.
Screen coordinates for `tap` and `swipe` are the pixels of the screenshot.
Send one command at a time and wait for it to finish.
Take a `shot` before you tap.
Never delete, uninstall or kill anything you did not create; ask me.
Do not press volume keys or start anything that makes sound.
One agent at a time.
```

Think before you do it. The agent gets real control of the phone: it can read
and delete your files and see your notifications in screenshots. Use a test
phone, without your SIM and personal data if you can.

## What it writes

The only file BRIΔGE keeps is your password, in its private folder on C:. The
log is in memory. `install` uploads the package to the same private folder and
deletes it afterwards. Files you `push` stay where you put them.

## Security

* No password, no access. The bridge then listens on the phone itself only and
  answers nothing but `ping`.
* With a password it serves only private addresses on the phone's own subnet,
  and checks the password with an HMAC-SHA1 challenge, so the password itself is
  not sent. The challenge is not from a cryptographically secure generator. Five
  wrong tries block that address for one minute.
* **Traffic is not encrypted, and the computer does not verify the phone.**
  Someone on the same network can read your files and screenshots in transit,
  slip commands into an open connection, or capture one login and then guess the
  password offline at full speed. Use a long random password, only on a network
  you trust, and close BRIΔGE when you are done.
* Connections over a USB cable are not supported in this version.

## Known limits

* `key` presses raw keys, not text: with the on-screen text field of the 808,
  digit codes came out as letters, the way a phone keypad types them.
* A screenshot of a dark or locked screen is black or shows the lock screen:
  `key menu`, then `swipe 20 350 350 350`.
* Video and OpenGL surfaces may not appear in screenshots.
* One `install` or `uninstall` at a time; it can take several minutes.

## Protocol

TCP port 7788, text, one request per line, fields separated by TAB. The phone
greets with `BRI4GE 1.1 <nonce>`; reply `auth <hex HMAC-SHA1(password, nonce)>`.
Every answer is any number of `= ` data lines and then one `OK` or `ERR` line.
`pc/bri4ge.py` is the reference client.

## Build it yourself

Builds against Qt 4.7 (LGPL) and the Symbian SDK, neither is included. With a
Symbian Qt 4.7 SDK (GCCE) on Linux (we build in a Docker container):

```
SYMBIAN_SDK=/path/to/sdk SIGN_CERT=my.cer SIGN_KEY=my.key ./build_sis.sh
```

See the top of `build_sis.sh` for details.

`vibrate()`, `Server::clients()` and the `linked()` signal are the API for skins
added with `SKIN_DIR`.

## How this was made

Built with heavy AI assistance: the code and this text were written largely by
AI agents, directed and tested on a real Nokia 808. We say so openly, as the
Symbian Developers community rules ask. Read the code before you trust it, and
report what breaks.

## License

The source code is GPL-3.0-or-later, see [LICENSE](LICENSE). The GPL covers
the source code only: the ΔGrid font and the ΔN1 design (name, icons, interface
graphics) are © ΔN1, all rights reserved, and are not under the GPL.

No warranty. BRIΔGE can delete files and remove applications, so use it at your
own risk.

---
<sub>Nokia, N-Gage and Symbian are trademarks of their respective owners. ΔN1 is not affiliated with them. But we dream about it.</sub>
