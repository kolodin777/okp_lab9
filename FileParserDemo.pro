QT += widgets concurrent
CONFIG += c++17
TARGET = FileParserDemo
TEMPLATE = app

SOURCES += main.cpp \
           fileparser.cpp \
           mainwindow.cpp

HEADERS += fileparser.h \
           mainwindow.h