// Perzistentna podešavanja (QSettings; isti ORG/APP kao Python verzija,
// pa obe aplikacije dele konfiguraciju).
#pragma once
#include <QSettings>
#include <QString>
#include <QMap>

namespace bc {


class Settings {
public:
    static Settings &instance();

    // Identitet
    QString serverId() const;         // očekivani ključ servera, iz pozivnice
    QString serverInvite() const;     // tajna, dok je server ne prihvati
    void setServerKey(const QString &id, const QString &invite);
    bool shareSystemInfo() const;
    void setShareSystemInfo(bool v);
    QString nickname() const;
    void setNickname(const QString &v);
    QString avatarPath() const;
    void setAvatarPath(const QString &v);
    QString defaultStatus() const;
    void setDefaultStatus(const QString &v);

    QString theme() const;
    void setTheme(const QString &v);

    bool useCentralServer() const;
    void setUseCentralServer(bool v);
    QString serverHost() const;
    void setServerHost(const QString &v);
    int serverPort() const;
    void setServerPort(int v);

    QString downloadDir() const;
    void setDownloadDir(const QString &v);

    bool readReceipts() const;
    void setReadReceipts(bool enabled);
    bool notifyOnMention() const;
    void setNotifyOnMention(bool v);
    bool showUnreadBadges() const;
    void setShowUnreadBadges(bool v);

    bool soundEnabled() const;
    void setSoundEnabled(bool v);
    double soundVolume() const;          // 0.0 - 1.0
    void setSoundVolume(double v);

    bool saveChatHistory() const;
    void setSaveChatHistory(bool v);

    bool autoAwayEnabled() const;
    void setAutoAwayEnabled(bool v);
    int autoAwayMinutes() const;
    void setAutoAwayMinutes(int v);

    QString networkInterfaceIp() const;
    void setNetworkInterfaceIp(const QString &v);

    QString language() const;
    void setLanguage(const QString &v);

    QString toggleHotkey() const;
    void setToggleHotkey(const QString &v);

    QMap<QString, QString> blockedUsers() const;   // client_id -> nadimak
    void setBlockedUsers(const QMap<QString, QString> &m);

    void sync();

    QSettings &raw() { return m_qs; }

private:
    Settings();
    bool boolValue(const char *key, bool def) const;
    mutable QSettings m_qs;
};

inline Settings &settings() { return Settings::instance(); }

} // namespace bc
