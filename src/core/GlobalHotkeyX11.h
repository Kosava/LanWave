// Interni X11 backend (izdvojen jer Xlib.h definiše makroe koji se sudaraju sa Qt-om).
#pragma once
#include <QString>
#include <functional>

namespace bc {

class X11Hotkey {
public:
    // qtKey: Qt::Key, qtMods: Qt::KeyboardModifiers kao int
    static X11Hotkey *create(int qtKey, int qtMods, std::function<void()> callback, QString *error);
    ~X11Hotkey();

private:
    X11Hotkey() = default;
    struct Priv;
    Priv *d = nullptr;
};

} // namespace bc
