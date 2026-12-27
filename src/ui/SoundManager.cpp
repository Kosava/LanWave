#include "SoundManager.h"
#include "../config/Settings.h"
#include "../core/Resources.h"

#include <QApplication>
#include <QUrl>

namespace bc {

SoundManager::SoundManager() {
    ensureResources();
    if (settings().soundEnabled()) loadEffects();
}

void SoundManager::loadEffects() {
    for (const char *name : {"message", "mention", "buzz"}) {
        auto fx = std::make_shared<QSoundEffect>();
        fx->setSource(QUrl(QStringLiteral("qrc:/sounds/%1.wav").arg(name)));
        m_effects.insert(name, fx);
    }
}

void SoundManager::play(const QString &name) {
    if (!settings().soundEnabled()) return;
    if (m_effects.isEmpty()) loadEffects();
    auto fx = m_effects.value(name);
    if (fx) {
        fx->setVolume(float(settings().soundVolume()));
        fx->play();
    } else {
        QApplication::beep();
    }
}

} // namespace bc
