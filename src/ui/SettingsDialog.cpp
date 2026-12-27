#include "SettingsDialog.h"
#include "../core/ServerAccess.h"
#include <QScrollArea>
#include "../config/Constants.h"
#include "../core/GlobalHotkey.h"
#include "../core/I18n.h"
#include "../core/NetworkInterfaces.h"
#include "../core/SystemInfo.h"

#include <QApplication>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace bc {

SettingsDialog::SettingsDialog(Settings &settings, const ThemeManager &themes, SettingsHost host, QWidget *parent)
    : QDialog(parent), m_s(settings), m_themes(themes), m_host(std::move(host)) {
    setWindowTitle(bc::tr("settings.title"));
    setMinimumWidth(460);
    setMinimumHeight(420);

    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget;
    layout->addWidget(tabs, 1);
    tabs->addTab(buildGeneralTab(), bc::tr("settings.tab_general"));
    tabs->addTab(buildNetworkTab(), bc::tr("settings.tab_network"));
    tabs->addTab(buildChatTab(), bc::tr("settings.tab_chat"));
    tabs->addTab(buildAboutTab(), bc::tr("settings.tab_about"));

    auto *row = new QHBoxLayout;
    auto *ok = new QPushButton(bc::tr("common.save"));
    auto *cancel = new QPushButton(bc::tr("common.cancel"));
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    row->addStretch(1);
    row->addWidget(ok);
    row->addWidget(cancel);
    layout->addLayout(row);
}

QWidget *SettingsDialog::buildGeneralTab() {
    auto *w = new QWidget;
    auto *form = new QFormLayout(w);

    nicknameEdit = new QLineEdit(m_s.nickname());
    form->addRow(bc::tr("settings.nickname"), nicknameEdit);

    auto *avatarRow = new QHBoxLayout;
    avatarPathEdit = new QLineEdit(m_s.avatarPath());
    avatarPathEdit->setReadOnly(true);
    auto *avatarBtn = new QPushButton(bc::tr("common.choose"));
    connect(avatarBtn, &QPushButton::clicked, this, &SettingsDialog::pickAvatar);
    avatarRow->addWidget(avatarPathEdit, 1);
    avatarRow->addWidget(avatarBtn);
    form->addRow(bc::tr("settings.avatar"), avatarRow);

    themeCombo = new QComboBox;
    themeCombo->addItems(m_themes.availableThemes());
    const int ti = themeCombo->findText(m_s.theme());
    if (ti >= 0) themeCombo->setCurrentIndex(ti);
    form->addRow(bc::tr("settings.theme"), themeCombo);

    languageCombo = new QComboBox;
    int sel = 0, i = 0;
    for (const auto &lang : i18n::availableLanguages()) {
        languageCombo->addItem(lang.second, lang.first);
        if (lang.first == m_s.language()) sel = i;
        ++i;
    }
    languageCombo->setCurrentIndex(sel);
    form->addRow(bc::tr("settings.language"), languageCombo);

    auto *langNote = new QLabel(bc::tr("settings.language_restart_note"));
    langNote->setWordWrap(true);
    form->addRow(langNote);

    hotkeyEdit = new QKeySequenceEdit(QKeySequence(m_s.toggleHotkey()));
    form->addRow(bc::tr("settings.toggle_hotkey"), hotkeyEdit);

    hotkeyStatusLabel = new QLabel;
    hotkeyStatusLabel->setWordWrap(true);
    refreshHotkeyStatus();
    form->addRow(hotkeyStatusLabel);

    auto *hkNote = new QLabel(bc::tr("settings.toggle_hotkey_note"));
    hkNote->setWordWrap(true);
    form->addRow(hkNote);
    return w;
}

void SettingsDialog::refreshHotkeyStatus() {
    if (!m_host.hotkeyActive) {
        hotkeyStatusLabel->setText(QString());
        return;
    }
    if (m_host.hotkeyActive()) {
        hotkeyStatusLabel->setText(bc::tr("settings.toggle_hotkey_active"));
    } else if (m_s.toggleHotkey().trimmed().isEmpty()) {
        hotkeyStatusLabel->setText(bc::tr("settings.toggle_hotkey_disabled"));
    } else {
        QString reason = m_host.hotkeyError ? m_host.hotkeyError() : QString();
        if (reason.isEmpty()) reason = "?";
        hotkeyStatusLabel->setText(bc::tr("settings.toggle_hotkey_inactive_fmt", {{"reason", reason}}));
    }
}

QWidget *SettingsDialog::buildNetworkTab() {
    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);

    auto *netGroup = new QGroupBox(bc::tr("settings.network_mode"));
    auto *netLayout = new QVBoxLayout(netGroup);
    p2pRadio = new QRadioButton(bc::tr("settings.mode_p2p"));
    serverRadio = new QRadioButton(bc::tr("settings.mode_server"));
    (m_s.useCentralServer() ? serverRadio : p2pRadio)->setChecked(true);
    netLayout->addWidget(p2pRadio);
    netLayout->addWidget(serverRadio);

    auto *serverForm = new QFormLayout;
    serverHostEdit = new QLineEdit(m_s.serverHost());
    serverPortSpin = new QSpinBox;
    serverPortSpin->setRange(1024, 65535);
    serverPortSpin->setValue(m_s.serverPort());
    inviteEdit = new QLineEdit;
    inviteEdit->setPlaceholderText(m_s.serverId().isEmpty() ? QStringLiteral("lanwave://…")
                                                            : QStringLiteral("Server je već podešen; nalepi novu pozivnicu za promenu"));
    serverForm->addRow("Pozivnica:", inviteEdit);
    serverForm->addRow(bc::tr("settings.server_host"), serverHostEdit);
    serverForm->addRow(bc::tr("settings.server_port"), serverPortSpin);
    netLayout->addLayout(serverForm);
    auto *note = new QLabel(bc::tr("settings.server_note"));
    note->setWordWrap(true);
    netLayout->addWidget(note);
    layout->addWidget(netGroup);
    shareInfoCheck = new QCheckBox("Drugima prikaži podatke o ovom računaru");
    shareInfoCheck->setToolTip("Ime računara, sistem, procesor, memorija i korisničko ime");
    shareInfoCheck->setChecked(m_s.shareSystemInfo());
    layout->addWidget(shareInfoCheck);

    auto *ifaceGroup = new QGroupBox(bc::tr("settings.network_interface"));
    auto *ifaceLayout = new QVBoxLayout(ifaceGroup);
    interfaceCombo = new QComboBox;
    interfaceCombo->addItem(bc::tr("settings.interface_auto"), QString());
    const auto ifaces = listNetworkInterfaces();
    const QString currentIp = m_s.networkInterfaceIp();
    int selIdx = 0, k = 0;
    for (const NetIface &f : ifaces) {
        interfaceCombo->addItem(QStringLiteral("%1 — %2").arg(f.name, f.ip), f.ip);
        if (f.ip == currentIp) selIdx = k + 1;
        ++k;
    }
    interfaceCombo->setCurrentIndex(selIdx);
    ifaceLayout->addWidget(interfaceCombo);
    auto *ifaceNote = new QLabel(bc::tr("settings.interface_note"));
    ifaceNote->setWordWrap(true);
    ifaceLayout->addWidget(ifaceNote);
    layout->addWidget(ifaceGroup);

    auto *advGroup = new QGroupBox(bc::tr("settings.advanced_network"));
    auto *adv = new QFormLayout(advGroup);
    const QStringList ips = sysinfo::localIps();
    auto *ipLabel = new QLabel(ips.isEmpty() ? bc::tr("settings.ip_not_found") : ips.join(", "));
    ipLabel->setWordWrap(true);
    ipLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    adv->addRow(bc::tr("settings.your_ip"), ipLabel);
    adv->addRow(bc::tr("settings.udp_port"), new QLabel(QString::number(UDP_DISCOVERY_PORT)));
    adv->addRow(bc::tr("settings.tcp_msg_port"), new QLabel(QString::number(TCP_MESSAGE_PORT)));
    auto *note2 = new QLabel(bc::tr("settings.advanced_note"));
    note2->setWordWrap(true);
    adv->addRow(note2);
    layout->addWidget(advGroup);
    layout->addStretch(1);
    auto *scroll = new QScrollArea;   // sadržaj je viši od prozora
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(w);
    scroll->viewport()->setAutoFillBackground(false);   // pozadinu daje tema
    w->setAutoFillBackground(false);
    return scroll;
}

QWidget *SettingsDialog::buildAboutTab() {
    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);
    layout->setSpacing(6);
    layout->addWidget(new QLabel(QStringLiteral("<h2>%1</h2>").arg(APP_NAME)));
    layout->addWidget(new QLabel(bc::tr("settings.version", {{"version", APP_VERSION}})));
    auto *desc = new QLabel(bc::tr("settings.about_description"));
    desc->setWordWrap(true);
    layout->addWidget(desc);
    layout->addStretch(1);
    return w;
}

QWidget *SettingsDialog::buildChatTab() {
    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);

    auto *notif = new QGroupBox(bc::tr("settings.notifications"));
    auto *nl = new QVBoxLayout(notif);
    mentionCheck = new QCheckBox(bc::tr("settings.notify_mention"));
    mentionCheck->setChecked(m_s.notifyOnMention());
    unreadCheck = new QCheckBox(bc::tr("settings.show_unread"));
    unreadCheck->setChecked(m_s.showUnreadBadges());
    nl->addWidget(mentionCheck);
    receiptsCheck = new QCheckBox("Šalji potvrde čitanja poruka");
    receiptsCheck->setChecked(m_s.readReceipts());
    nl->addWidget(receiptsCheck);
    nl->addWidget(unreadCheck);
    layout->addWidget(notif);

    auto *statusGroup = new QGroupBox(bc::tr("settings.status_group"));
    auto *sl = new QVBoxLayout(statusGroup);
    autoAwayCheck = new QCheckBox(bc::tr("settings.auto_away"));
    autoAwayCheck->setChecked(m_s.autoAwayEnabled());
    sl->addWidget(autoAwayCheck);
    auto *aaRow = new QHBoxLayout;
    aaRow->addWidget(new QLabel(bc::tr("settings.auto_away_minutes")));
    autoAwayMinutesSpin = new QSpinBox;
    autoAwayMinutesSpin->setRange(1, 120);
    autoAwayMinutesSpin->setValue(m_s.autoAwayMinutes());
    autoAwayMinutesSpin->setSuffix(" " + bc::tr("common.minutes_suffix"));
    aaRow->addWidget(autoAwayMinutesSpin);
    aaRow->addStretch(1);
    sl->addLayout(aaRow);
    auto *awayNote = new QLabel(bc::tr("settings.auto_away_note"));
    awayNote->setWordWrap(true);
    sl->addWidget(awayNote);
    layout->addWidget(statusGroup);

    auto *soundGroup = new QGroupBox(bc::tr("settings.sound_group"));
    auto *sg = new QVBoxLayout(soundGroup);
    soundCheck = new QCheckBox(bc::tr("settings.sound_enabled"));
    soundCheck->setChecked(m_s.soundEnabled());
    sg->addWidget(soundCheck);
    auto *volRow = new QHBoxLayout;
    volRow->addWidget(new QLabel(bc::tr("settings.volume")));
    volumeSlider = new QSlider(Qt::Horizontal);
    volumeSlider->setRange(0, 100);
    volumeSlider->setValue(int(m_s.soundVolume() * 100));
    auto *volLabel = new QLabel(QStringLiteral("%1%").arg(volumeSlider->value()));
    connect(volumeSlider, &QSlider::valueChanged, volLabel, [volLabel](int v) { volLabel->setText(QStringLiteral("%1%").arg(v)); });
    volRow->addWidget(volumeSlider, 1);
    volRow->addWidget(volLabel);
    sg->addLayout(volRow);
    auto *testBtn = new QPushButton(bc::tr("settings.test_sound"));
    connect(testBtn, &QPushButton::clicked, this, [this] {
        if (m_host.playTestSound) m_host.playTestSound(volumeSlider->value() / 100.0);
        else QApplication::beep();
    });
    sg->addWidget(testBtn);
    layout->addWidget(soundGroup);

    auto *histGroup = new QGroupBox(bc::tr("settings.history_group"));
    auto *hl = new QVBoxLayout(histGroup);
    saveHistoryCheck = new QCheckBox(bc::tr("settings.save_history"));
    saveHistoryCheck->setChecked(m_s.saveChatHistory());
    hl->addWidget(saveHistoryCheck);
    auto *clearBtn = new QPushButton(bc::tr("settings.clear_history"));
    connect(clearBtn, &QPushButton::clicked, this, &SettingsDialog::clearAllHistory);
    hl->addWidget(clearBtn);
    layout->addWidget(histGroup);

    auto *blockGroup = new QGroupBox(bc::tr("settings.blocked_users"));
    auto *bl = new QVBoxLayout(blockGroup);
    blockedList = new QListWidget;
    reloadBlockedList();
    bl->addWidget(blockedList);
    auto *ubRow = new QHBoxLayout;
    auto *ubBtn = new QPushButton(bc::tr("settings.unblock_selected"));
    connect(ubBtn, &QPushButton::clicked, this, &SettingsDialog::unblockSelected);
    ubRow->addStretch(1);
    ubRow->addWidget(ubBtn);
    bl->addLayout(ubRow);
    layout->addWidget(blockGroup, 1);
    return w;
}

void SettingsDialog::clearAllHistory() {
    if (!m_host.clearHistory) return;
    const auto r = QMessageBox::question(this, bc::tr("settings.clear_history_title"),
                                         bc::tr("settings.clear_history_confirm"),
                                         QMessageBox::Yes | QMessageBox::No);
    if (r == QMessageBox::Yes) m_host.clearHistory();
}

void SettingsDialog::reloadBlockedList() {
    blockedList->clear();
    const auto blocked = m_s.blockedUsers();
    if (blocked.isEmpty()) {
        auto *item = new QListWidgetItem(bc::tr("settings.no_blocked_users"));
        item->setFlags(Qt::NoItemFlags);
        blockedList->addItem(item);
        return;
    }
    for (auto it = blocked.begin(); it != blocked.end(); ++it) {
        auto *item = new QListWidgetItem(QStringLiteral("%1  (%2…)").arg(it.value(), it.key().left(8)));
        item->setData(Qt::UserRole, it.key());
        blockedList->addItem(item);
    }
}

void SettingsDialog::unblockSelected() {
    QListWidgetItem *item = blockedList->currentItem();
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    if (id.isEmpty() || !m_host.unblockUser) return;
    m_host.unblockUser(id);
    reloadBlockedList();
}

void SettingsDialog::pickAvatar() {
    const QString path = QFileDialog::getOpenFileName(this, bc::tr("settings.pick_avatar_title"), QString(),
                                                      bc::tr("settings.pick_avatar_filter"));
    if (!path.isEmpty()) avatarPathEdit->setText(path);
}

void SettingsDialog::applyToSettings() {
    const QString nick = nicknameEdit->text().trimmed();
    m_s.setNickname(nick.isEmpty() ? m_s.nickname() : nick);
    m_s.setAvatarPath(avatarPathEdit->text());
    m_s.setTheme(themeCombo->currentText());
    const QString lang = languageCombo->currentData().toString();
    m_s.setLanguage(lang.isEmpty() ? QStringLiteral("sr") : lang);

    const QString hk = hotkeyEdit->keySequence().toString();
    if (hk.isEmpty()) {
        m_s.setToggleHotkey(QString());
    } else if (isValidQtHotkey(hk)) {
        m_s.setToggleHotkey(hk);
    } else {
        QMessageBox::warning(this, bc::tr("settings.title"),
                             bc::tr("settings.toggle_hotkey_invalid_fmt", {{"hotkey", hk}}));
        hotkeyEdit->setKeySequence(QKeySequence(m_s.toggleHotkey()));
    }
    m_s.setUseCentralServer(serverRadio->isChecked());
    const QString host = serverHostEdit->text().trimmed();
    m_s.setServerHost(host.isEmpty() ? QStringLiteral("127.0.0.1") : host);
    m_s.setServerPort(serverPortSpin->value());
    m_s.setShareSystemInfo(shareInfoCheck->isChecked());
    if (const QString link = inviteEdit->text().trimmed(); !link.isEmpty()) {
        const ServerAddress a = ServerAddress::parse(link);
        if (a.isValid()) {
            m_s.setServerHost(a.host);
            m_s.setServerPort(a.port);
            m_s.setServerKey(a.serverId, a.secret);
            m_s.setUseCentralServer(true);
        } else {
            QMessageBox::warning(this, bc::tr("settings.title"), "Pozivnica nije ispravna. Kopiraj ceo tekst koji počinje sa lanwave://");
        }
    }
    m_s.setNetworkInterfaceIp(interfaceCombo->currentData().toString());
    m_s.setReadReceipts(receiptsCheck->isChecked());
    m_s.setNotifyOnMention(mentionCheck->isChecked());
    m_s.setShowUnreadBadges(unreadCheck->isChecked());
    m_s.setAutoAwayEnabled(autoAwayCheck->isChecked());
    m_s.setAutoAwayMinutes(autoAwayMinutesSpin->value());
    m_s.setSoundEnabled(soundCheck->isChecked());
    m_s.setSoundVolume(volumeSlider->value() / 100.0);
    m_s.setSaveChatHistory(saveHistoryCheck->isChecked());
    m_s.sync();
}

} // namespace bc
