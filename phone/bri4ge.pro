# BRIΔGE - phone side. Qt 4.7 SDK for Symbian^3 (Anna / Belle).
TEMPLATE = app
TARGET = BRI4GE
VERSION = 1.1.0
QT += core gui network
CONFIG += release

HEADERS += server.h device.h screen.h
SOURCES += main.cpp server.cpp device.cpp screen.cpp

symbian {
    TARGET.UID3 = 0xE0D8B21D
    # SwEvent, ReadDeviceData, TrustedUI, PowerMgmt, NetworkControl and AllFiles are not
    # user grantable: the SIS needs a phone with an open installer (see README).
    TARGET.CAPABILITY = NetworkServices LocalServices ReadUserData WriteUserData UserEnvironment \
                        SwEvent ReadDeviceData TrustedUI PowerMgmt NetworkControl AllFiles
    TARGET.EPOCSTACKSIZE = 0x14000
    TARGET.EPOCHEAPSIZE = 0x100000 0x2000000
    QMAKE_ELF2E32_FLAGS -= --compressionmethod bytepair
    QMAKE_ELF2E32_FLAGS += --compressionmethod inflate
    DEPLOYMENT.display_name = BRIΔGE
    INCLUDEPATH += $$MW_LAYER_SYSTEMINCLUDE
    LIBS += -lefsrv -lhal -lws32 -lcone -lfbscli -lapgrfx -lapparc \
            -lsisregistryclient -lswinstcli -lesock -lhwrmvibraclient
}
