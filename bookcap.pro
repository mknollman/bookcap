QT += core gui qml quick quickcontrols2

CONFIG += c++17 release
TARGET = bookcap
TEMPLATE = app

INCLUDEPATH += src
LIBS += -lwayland-client -lLayerShellQtInterface

HEADERS += \
    src/backend.h \
    src/pointer.h \
    src/selector.h \
    src/theme.h \
    src/translator.h \
    src/util.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/pointer.cpp \
    src/selector.cpp \
    src/theme.cpp \
    src/translator.cpp \
    src/util.cpp \
    src/wlr-virtual-pointer-protocol.c

RESOURCES += src/resources.qrc
