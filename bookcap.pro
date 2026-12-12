QT += core gui qml quick quickcontrols2

CONFIG += c++17 release
TARGET = bookcap
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/theme.h \
    src/translator.h \
    src/util.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/theme.cpp \
    src/translator.cpp \
    src/util.cpp

RESOURCES += src/resources.qrc
