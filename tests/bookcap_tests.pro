QT += core testlib

CONFIG += c++17 console testcase
TEMPLATE = app
TARGET = bookcap_tests

INCLUDEPATH += ../src

SOURCES += \
    bookcap_tests.cpp \
    ../src/util.cpp
