#pragma once

#include <QtGlobal>

namespace MultiView {

// Private pipes between two instances of the same executable. stdin carries
// one JSON line followed by fixed-size commands. stdout carries length-prefixed
// H.264 access units. A zero length signals remote disconnection.
constexpr int Width = 1280;
constexpr int Height = 720;
constexpr quint32 MaxFrameBytes = 4 * 1024 * 1024;

struct Command {
    enum Type : qint16 { Move, Button, Key, Scroll, RequestIdr };
    Type type;
    qint16 a, b, c;
};
static_assert(sizeof(Command) == 8, "Invalid pipe command size");

enum Result { Success, InvalidHost, NoDesktop, LaunchFailed, StreamFailed, Disconnected };

int runWorker();

}
