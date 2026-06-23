QT += core gui widgets opengl multimedia openglwidgets
CONFIG += c++17

TARGET = MediaPlayer
TEMPLATE = app

# The following define makes your compiler emit warnings if you use
# any feature of Qt which has been marked as deprecated (the exact warnings
# depend on your compiler). Please consult the documentation of the
# deprecated API in order to know how to port your code away from it.
DEFINES += QT_DEPRECATED_WARNINGS

# You can also make your code fail to compile if you use deprecated APIs.
# In order to do so, uncomment the following line.
# You can also select to disable deprecated APIs only up to a certain version of Qt.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

# FFmpeg 路径（根据你的安装位置修改）
INCLUDEPATH += $$PWD/include/ffmpeg
LIBS += -L$$PWD/libs/ffmpeg
LIBS += -lavformat -lavcodec -lavutil -lswscale -lswresample # -lz -lm

include($$PWD/src/ui/ui.pri)

SOURCES += \
    src/main.cpp \
    src/utils/decode.cpp \
    src/utils/decodeworker.cpp \
    src/utils/audiooutput.cpp \
    src/utils/ffmpeg_utils.cpp

HEADERS += \
    src/utils/decode.h \
    src/utils/decodeworker.h \
    src/utils/audiooutput.h \
    src/utils/ffmpeg_utils.h

RESOURCES += resources.qrc

FORMS += \
    dialog.ui