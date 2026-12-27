// Zvučna obaveštenja (QSoundEffect); fallback na QApplication::beep().
#pragma once
#include <QHash>
#include <QSoundEffect>
#include <memory>

namespace bc {
class SoundManager {
public:
    SoundManager();
    void playMessage() { play("message"); }
    void playMention() { play("mention"); }
    void playBuzz() { play("buzz"); }
private:
    void loadEffects();
    void play(const QString &name);
    QHash<QString, std::shared_ptr<QSoundEffect>> m_effects;
};
} // namespace bc
