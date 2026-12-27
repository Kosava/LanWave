#include "GlobalHotkey.h"

#include <QGuiApplication>
#include <QKeySequence>
#include <QtGlobal>

#ifdef Q_OS_WIN
#  include <QAbstractNativeEventFilter>
#  include <windows.h>
#endif

#if defined(LANWAVE_HAVE_X11)
#  include "GlobalHotkeyX11.h"
#endif

namespace bc {

static bool isModifierKey(int k) {
    return k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta ||
           k == Qt::Key_AltGr || k == Qt::Key_Super_L || k == Qt::Key_Super_R;
}

static bool isSupportedKey(int k) {
    if (k >= Qt::Key_A && k <= Qt::Key_Z) return true;
    if (k >= Qt::Key_0 && k <= Qt::Key_9) return true;
    if (k >= Qt::Key_F1 && k <= Qt::Key_F24) return true;
    switch (k) {
    case Qt::Key_Space: case Qt::Key_Tab: case Qt::Key_Escape: case Qt::Key_Return: case Qt::Key_Enter:
    case Qt::Key_Backspace: case Qt::Key_Delete: case Qt::Key_Insert: case Qt::Key_Home: case Qt::Key_End:
    case Qt::Key_PageUp: case Qt::Key_PageDown: case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_Left:
    case Qt::Key_Right:
        return true;
    default:
        return false;
    }
}

bool parseQtHotkey(const QString &textIn, HotkeySpec *out, QString *error) {
    auto fail = [&](const QString &why) {
        if (error) *error = why;
        return false;
    };
    const QString text = textIn.trimmed();
    if (text.isEmpty()) return fail(QStringLiteral("prazna prečica"));
    const QKeySequence seq = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (seq.isEmpty() || seq.count() < 1) return fail(QStringLiteral("neispravna prečica: '%1'").arg(text));
    const QKeyCombination kc = seq[0];
    const int key = int(kc.key());
    if (key == 0 || key == Qt::Key_unknown) return fail(QStringLiteral("nepoznat taster u prečici: '%1'").arg(text));
    if (isModifierKey(key))
        return fail(QStringLiteral("prečica mora imati bar jedan ne-modifikator taster: '%1'").arg(text));
    if (!isSupportedKey(key)) return fail(QStringLiteral("nepodržan taster u prečici: '%1'").arg(text));
    if (out) {
        out->qtKey = key;
        out->mods = kc.keyboardModifiers();
    }
    return true;
}

bool isValidQtHotkey(const QString &text) { return parseQtHotkey(text, nullptr, nullptr); }

// ============================================================ Windows backend
#ifdef Q_OS_WIN
namespace {
unsigned winVk(int k) {
    if (k >= Qt::Key_A && k <= Qt::Key_Z) return unsigned(k);
    if (k >= Qt::Key_0 && k <= Qt::Key_9) return unsigned(k);
    if (k >= Qt::Key_F1 && k <= Qt::Key_F24) return 0x70u + unsigned(k - Qt::Key_F1);
    switch (k) {
    case Qt::Key_Space: return 0x20;
    case Qt::Key_Tab: return 0x09;
    case Qt::Key_Escape: return 0x1B;
    case Qt::Key_Return: case Qt::Key_Enter: return 0x0D;
    case Qt::Key_Backspace: return 0x08;
    case Qt::Key_Delete: return 0x2E;
    case Qt::Key_Insert: return 0x2D;
    case Qt::Key_Home: return 0x24;
    case Qt::Key_End: return 0x23;
    case Qt::Key_PageUp: return 0x21;
    case Qt::Key_PageDown: return 0x22;
    case Qt::Key_Left: return 0x25;
    case Qt::Key_Up: return 0x26;
    case Qt::Key_Right: return 0x27;
    case Qt::Key_Down: return 0x28;
    default: return 0;
    }
}
} // namespace

struct GlobalHotkey::Impl : public QAbstractNativeEventFilter {
    GlobalHotkey *owner = nullptr;
    int id = 0x4243;   // 'BC'
    bool registered = false;

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *) override {
        if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
            MSG *msg = static_cast<MSG *>(message);
            if (msg->message == WM_HOTKEY && int(msg->wParam) == id) {
                emit owner->activated();
                return true;
            }
        }
        return false;
    }
    bool registerKey(const HotkeySpec &s, QString *err) {
        UINT mods = MOD_NOREPEAT;
        if (s.mods & Qt::ControlModifier) mods |= MOD_CONTROL;
        if (s.mods & Qt::ShiftModifier) mods |= MOD_SHIFT;
        if (s.mods & Qt::AltModifier) mods |= MOD_ALT;
        if (s.mods & Qt::MetaModifier) mods |= MOD_WIN;
        const unsigned vk = winVk(s.qtKey);
        if (!vk) { *err = QStringLiteral("nepodržan taster"); return false; }
        if (!RegisterHotKey(nullptr, id, mods, vk)) {
            *err = QStringLiteral("RegisterHotKey nije uspeo (kod %1) - prečicu verovatno već koristi druga aplikacija")
                       .arg(GetLastError());
            return false;
        }
        registered = true;
        QCoreApplication::instance()->installNativeEventFilter(this);
        return true;
    }
    void unregisterKey() {
        if (registered) {
            UnregisterHotKey(nullptr, id);
            QCoreApplication::instance()->removeNativeEventFilter(this);
            registered = false;
        }
    }
};
#elif defined(LANWAVE_HAVE_X11)
struct GlobalHotkey::Impl {
    X11Hotkey *x11 = nullptr;
};
#else
struct GlobalHotkey::Impl {};
#endif

GlobalHotkey::GlobalHotkey(QObject *parent) : QObject(parent), m_impl(new Impl) {
#ifdef Q_OS_WIN
    m_impl->owner = this;
#endif
}

GlobalHotkey::~GlobalHotkey() { stop(); }

bool GlobalHotkey::start(const QString &qtHotkey) {
    stop();
    HotkeySpec spec;
    QString err;
    if (!parseQtHotkey(qtHotkey, &spec, &err)) {
        m_lastError = err;
        return false;
    }
#ifdef Q_OS_WIN
    if (!m_impl->registerKey(spec, &err)) { m_lastError = err; return false; }
#elif defined(LANWAVE_HAVE_X11)
    if (QGuiApplication::platformName() != QLatin1String("xcb")) {
        m_lastError = QStringLiteral("globalne prečice nisu podržane na Wayland-u (platforma: '%1') - "
                                     "pokreni sesiju na X11 ili koristi prečicu iz sistemskih podešavanja")
                          .arg(QGuiApplication::platformName());
        return false;
    }
    m_impl->x11 = X11Hotkey::create(spec.qtKey, int(spec.mods), [this] { emit activated(); }, &err);
    if (!m_impl->x11) { m_lastError = err; return false; }
#else
    m_lastError = QStringLiteral("globalne prečice nisu podržane na ovoj platformi");
    return false;
#endif
    m_active = true;
    m_lastError.clear();
    return true;
}

void GlobalHotkey::stop() {
#ifdef Q_OS_WIN
    m_impl->unregisterKey();
#elif defined(LANWAVE_HAVE_X11)
    if (m_impl->x11) { delete m_impl->x11; m_impl->x11 = nullptr; }
#endif
    m_active = false;
}

} // namespace bc
