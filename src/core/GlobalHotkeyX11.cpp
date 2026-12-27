#include "GlobalHotkeyX11.h"

#include <QSocketNotifier>
#include <QtGlobal>

#include <X11/Xlib.h>
#include <X11/keysym.h>

namespace bc {

namespace {
bool g_grabFailed = false;
int grabErrorHandler(Display *, XErrorEvent *) {
    g_grabFailed = true;
    return 0;
}

KeySym toKeysym(int qtKey) {
    if (qtKey >= 0x41 && qtKey <= 0x5a) return KeySym(qtKey + 32);   // A-Z -> a-z
    if (qtKey >= 0x20 && qtKey <= 0x7e) return KeySym(qtKey);
    if (qtKey >= 0x01000030 && qtKey <= 0x01000047) return KeySym(XK_F1 + (qtKey - 0x01000030));
    switch (qtKey) {
    case 0x01000000: return XK_Escape;
    case 0x01000001: return XK_Tab;
    case 0x01000003: return XK_BackSpace;
    case 0x01000004: return XK_Return;
    case 0x01000005: return XK_KP_Enter;
    case 0x01000006: return XK_Insert;
    case 0x01000007: return XK_Delete;
    case 0x01000010: return XK_Home;
    case 0x01000011: return XK_End;
    case 0x01000012: return XK_Left;
    case 0x01000013: return XK_Up;
    case 0x01000014: return XK_Right;
    case 0x01000015: return XK_Down;
    case 0x01000016: return XK_Prior;
    case 0x01000017: return XK_Next;
    default: return NoSymbol;
    }
}
} // namespace

struct X11Hotkey::Priv {
    Display *dpy = nullptr;
    Window root = 0;
    int keycode = 0;
    unsigned baseMods = 0;
    QSocketNotifier *notifier = nullptr;
    std::function<void()> cb;
    static constexpr unsigned kLockVariants[4] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};

    void ungrab() {
        if (!dpy || !keycode) return;
        for (unsigned v : kLockVariants) XUngrabKey(dpy, keycode, baseMods | v, root);
        XSync(dpy, False);
    }
    void drain() {
        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == KeyPress && ev.xkey.keycode == unsigned(keycode)) {
                if (cb) cb();
            }
        }
    }
};
constexpr unsigned X11Hotkey::Priv::kLockVariants[4];

X11Hotkey *X11Hotkey::create(int qtKey, int qtMods, std::function<void()> callback, QString *error) {
    Display *dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        *error = QStringLiteral("ne mogu da otvorim X11 display (DISPLAY nije postavljen?)");
        return nullptr;
    }
    const KeySym sym = toKeysym(qtKey);
    const int keycode = sym == NoSymbol ? 0 : XKeysymToKeycode(dpy, sym);
    if (!keycode) {
        XCloseDisplay(dpy);
        *error = QStringLiteral("taster nema X11 keycode na trenutnom rasporedu tastature");
        return nullptr;
    }
    unsigned mods = 0;
    if (qtMods & Qt::ControlModifier) mods |= ControlMask;
    if (qtMods & Qt::ShiftModifier) mods |= ShiftMask;
    if (qtMods & Qt::AltModifier) mods |= Mod1Mask;
    if (qtMods & Qt::MetaModifier) mods |= Mod4Mask;

    Window root = DefaultRootWindow(dpy);
    g_grabFailed = false;
    auto *oldHandler = XSetErrorHandler(grabErrorHandler);
    for (unsigned v : Priv::kLockVariants)
        XGrabKey(dpy, keycode, mods | v, root, False, GrabModeAsync, GrabModeAsync);
    XSync(dpy, False);
    XSetErrorHandler(oldHandler);
    if (g_grabFailed) {
        for (unsigned v : Priv::kLockVariants) XUngrabKey(dpy, keycode, mods | v, root);
        XCloseDisplay(dpy);
        *error = QStringLiteral("XGrabKey nije uspeo - ta prečica je već zauzeta (npr. od strane desktop okruženja "
                                "ili druge aplikacije)");
        return nullptr;
    }

    auto *h = new X11Hotkey;
    h->d = new Priv;
    h->d->dpy = dpy;
    h->d->root = root;
    h->d->keycode = keycode;
    h->d->baseMods = mods;
    h->d->cb = std::move(callback);
    h->d->notifier = new QSocketNotifier(ConnectionNumber(dpy), QSocketNotifier::Read);
    QObject::connect(h->d->notifier, &QSocketNotifier::activated, h->d->notifier, [d = h->d] { d->drain(); });
    return h;
}

X11Hotkey::~X11Hotkey() {
    if (!d) return;
    delete d->notifier;
    d->ungrab();
    if (d->dpy) XCloseDisplay(d->dpy);
    delete d;
}

} // namespace bc
