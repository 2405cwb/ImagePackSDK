!linux: error("ImagePackLinux.pro requires Linux")
isEmpty(SDK_LIB_DIR): error("Use Build_Linux_Release.sh to select an SDK output directory")

TEMPLATE = lib
TARGET = ImagePack
VERSION = 1.1.1
CONFIG += shared release c++11
CONFIG -= qt staticlib app_bundle

DESTDIR = $$SDK_LIB_DIR
OBJECTS_DIR = $$OUT_PWD/obj
DEFINES += _FILE_OFFSET_BITS=64
QMAKE_CXXFLAGS += -finput-charset=UTF-8 -fexec-charset=UTF-8
LIBS += -lturbojpeg

SOURCES += Core/ImagePack.cpp Dll/ImagePackApi.cpp
HEADERS += Core/ImagePack.h Dll/ImagePackApi.h SDK/include/ImagePackApi.h

target.path = /usr/local/lib
api_headers.files = SDK/include/ImagePackApi.h
api_headers.path = /usr/local/include/ImagePack
INSTALLS += target api_headers
