QT += core gui widgets
CONFIG += c++11 warn_on
TEMPLATE = app
TARGET = ImagePackQtTester

SDK_ROOT = $$clean_path($$PWD/../SDK)
INCLUDEPATH += $$SDK_ROOT/include

# 此测试工程绝不编译 Core/ImagePack.cpp，只通过 DLL SDK。
win32 {
    CONFIG(debug, debug|release) {
        SDK_CFG = Debug
    } else {
        SDK_CFG = Release
    }

    # 当前发布建议统一 x64；如果你使用 Win32 Qt，请把 x64 改为 Win32。
    SDK_LIB_DIR = $$clean_path($$SDK_ROOT/lib/x64/$$SDK_CFG)
    SDK_BIN_DIR = $$clean_path($$SDK_ROOT/bin/x64/$$SDK_CFG)
    LIBS += -L$$SDK_LIB_DIR -lImagePack

    DESTDIR = $$OUT_PWD/bin
    QMAKE_POST_LINK += $$quote(cmd /c copy /Y "$$shell_path($$SDK_BIN_DIR/ImagePack.dll)" "$$shell_path($$DESTDIR/ImagePack.dll)" >nul) $$escape_expand(\n\t)
}

SOURCES += \
    main.cpp \
    ImagePackTesterWindow.cpp

HEADERS += \
    ImagePackTesterWindow.h \
    $$SDK_ROOT/include/ImagePackApi.h
