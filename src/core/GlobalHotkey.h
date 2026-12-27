// Globalna (sistemska) prečica za prikaz/sakrivanje glavnog prozora iz traya.
// Nativna implementacija bez spoljnih biblioteka:
//   Windows : RegisterHotKey + native event filter
//   Linux   : X11 XGrabKey (libX11) - radi na X11 sesijama (LXQt, XFCE, KDE X11...)
//   Wayland : nije podržano (protokol namerno zabranjuje globalno hvatanje tastera)
#pragma once
#include <QKeyCombination>
#include <QObject>
#include <QString>
#include <memory>

namespace bc {

struct HotkeySpec {
    int qtKey = 0;                          // Qt::Key
    Qt::KeyboardModifiers mods;
};

// Parsira Qt "portable" tekst ('Ctrl+Shift+B'); false + razlog ako nije validna.
bool parseQtHotkey(const QString &text, HotkeySpec *out, QString *error = nullptr);
bool isValidQtHotkey(const QString &text);

class GlobalHotkey : public QObject {
    Q_OBJECT
public:
    explicit GlobalHotkey(QObject *parent = nullptr);
    ~GlobalHotkey() override;

    bool start(const QString &qtHotkey);
    void stop();
    bool isActive() const { return m_active; }
    QString lastError() const { return m_lastError; }

signals:
    void activated();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    bool m_active = false;
    QString m_lastError;
};

} // namespace bc
