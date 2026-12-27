// Dijalog za podešavanja (Opšte / Mreža / Chat / O programu).
#pragma once
#include "ThemeManager.h"
#include "../config/Settings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <functional>

namespace bc {

// Veza ka glavnom prozoru (bez cikličnih include-ova); sve je opciono.
struct SettingsHost {
    std::function<bool()> hotkeyActive;
    std::function<QString()> hotkeyError;
    std::function<void(double)> playTestSound;
    std::function<void()> clearHistory;
    std::function<void(const QString &)> unblockUser;
};

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(Settings &settings, const ThemeManager &themes, SettingsHost host = {}, QWidget *parent = nullptr);
    void applyToSettings();

    QLineEdit *nicknameEdit = nullptr;
    QComboBox *themeCombo = nullptr, *languageCombo = nullptr, *interfaceCombo = nullptr;
    QKeySequenceEdit *hotkeyEdit = nullptr;
    QRadioButton *p2pRadio = nullptr, *serverRadio = nullptr;
    QLineEdit *serverHostEdit = nullptr, *inviteEdit = nullptr, *avatarPathEdit = nullptr;
    QSpinBox *serverPortSpin = nullptr, *autoAwayMinutesSpin = nullptr;
    QCheckBox *receiptsCheck = nullptr;
    QCheckBox *mentionCheck = nullptr, *unreadCheck = nullptr, *autoAwayCheck = nullptr, *soundCheck = nullptr,
              *saveHistoryCheck = nullptr, *shareInfoCheck = nullptr;
    QSlider *volumeSlider = nullptr;
    QListWidget *blockedList = nullptr;
    QLabel *hotkeyStatusLabel = nullptr;

private:
    QWidget *buildGeneralTab();
    QWidget *buildNetworkTab();
    QWidget *buildChatTab();
    QWidget *buildAboutTab();
    void refreshHotkeyStatus();
    void reloadBlockedList();
    void unblockSelected();
    void pickAvatar();
    void clearAllHistory();

    Settings &m_s;
    const ThemeManager &m_themes;
    SettingsHost m_host;
};

} // namespace bc
