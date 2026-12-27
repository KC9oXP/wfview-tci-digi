# Transmit audio while the window is busy (see test_txstall.cpp).
TEMPLATE = app
TARGET = test_txstall
QT += core network websockets
QT -= gui
CONFIG += c++17 console
CONFIG -= app_bundle
win32 {
    msvc: QMAKE_CXXFLAGS += /utf-8
    DEFINES += _USE_MATH_DEFINES NOMINMAX
}
INCLUDEPATH += $$PWD $$PWD/../src $$PWD/../engine
HEADERS += ../src/TciClient.h ../src/TciLink.h ../src/tciprotocol.h
SOURCES += test_txstall.cpp ../src/TciClient.cpp ../src/TciLink.cpp ../src/tciprotocol.cpp
