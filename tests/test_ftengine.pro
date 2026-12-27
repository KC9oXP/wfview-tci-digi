# FT8 / FT4 engine test (see test_ftengine.cpp). Needs the FT library
# (engine/wsjtx/build-ftx.sh) copied next to the test executable.
TEMPLATE = app
TARGET = test_ftengine
QT += core
QT -= gui
CONFIG += c++17 console
CONFIG -= app_bundle
DEFINES += APP_VERSION=\\\"test\\\"
win32 {
    msvc: QMAKE_CXXFLAGS += /utf-8
    DEFINES += _USE_MATH_DEFINES NOMINMAX
    LIBS += -lshell32
}
INCLUDEPATH += $$PWD $$PWD/../src $$PWD/../engine
HEADERS += ../src/FtEngine.h ../src/ModemEngine.h ../src/FtxLibrary.h ../src/AppPaths.h \
    ../src/ClockSet.h ../engine/ftxclock.h ../engine/ftxqso.h ../engine/fttxsource.h ../engine/modemtxsource.h ../engine/audioresampler.h
SOURCES += test_ftengine.cpp ../src/FtEngine.cpp ../src/AsyncAppend.cpp ../src/ClockSet.cpp ../src/ModemEngine.cpp ../src/FtxLibrary.cpp ../src/AppPaths.cpp \
    ../engine/modemtxsource.cpp ../engine/pskcore.cpp ../engine/cwtxcore.cpp ../engine/hellcore.cpp
