QT += core network testlib
CONFIG += testcase c++17 link_pkgconfig
TEMPLATE = app
TARGET = kiwix-desktop-tests

INCLUDEPATH += ../src
PKGCONFIG += libkiwix libzim
DEFINES += OPDS_FIXTURE_PATH=\\\"$$PWD/fixtures/catalog.xml\\\"

SOURCES += \
    opdsrequestmanager_test.cpp \
    ../src/catalogsearchdebouncer.cpp \
    ../src/opdsrequestmanager.cpp

HEADERS += \
    ../src/catalogsearchdebouncer.h \
    ../src/contentmanagerfilter.h \
    ../src/opdsrequestmanager.h
