#include "Settings.h"
#include "Constants.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSysInfo>
#include <algorithm>

namespace bc {

Settings &Settings::instance() {
    static Settings s;
    return s;
}

Settings::Settings() : m_qs(ORG_NAME, APP_NAME) {}

bool Settings::boolValue(const char *key, bool def) const {
    const QVariant v = m_qs.value(QLatin1String(key), def);
    const QString s = v.toString().toLower();
    if (s == QLatin1String("true") || s == QLatin1String("1")) return true;
    if (s == QLatin1String("false") || s == QLatin1String("0")) return false;
    return v.toBool();
}

QString Settings::serverId() const { return m_qs.value(QStringLiteral("server_id")).toString(); }
QString Settings::serverInvite() const { return m_qs.value(QStringLiteral("server_invite")).toString(); }
void Settings::setServerKey(const QString &id, const QString &invite) {
    m_qs.setValue(QStringLiteral("server_id"), id);
    if (invite.isEmpty()) m_qs.remove(QStringLiteral("server_invite"));
    else m_qs.setValue(QStringLiteral("server_invite"), invite);
}
bool Settings::shareSystemInfo() const { return boolValue("share_system_info", false); }
void Settings::setShareSystemInfo(bool v) { m_qs.setValue(QStringLiteral("share_system_info"), v); }

QString Settings::nickname() const {
    QString def = QSysInfo::machineHostName();
    if (def.isEmpty()) def = QStringLiteral("User");
    return m_qs.value(QStringLiteral("nickname"), def).toString();
}
void Settings::setNickname(const QString &v) { m_qs.setValue(QStringLiteral("nickname"), v); }

QString Settings::avatarPath() const { return m_qs.value(QStringLiteral("avatar_path"), QString()).toString(); }
void Settings::setAvatarPath(const QString &v) { m_qs.setValue(QStringLiteral("avatar_path"), v); }

QString Settings::defaultStatus() const { return m_qs.value(QStringLiteral("default_status"), STATUS_ONLINE).toString(); }
void Settings::setDefaultStatus(const QString &v) { m_qs.setValue(QStringLiteral("default_status"), v); }

QString Settings::theme() const { return m_qs.value(QStringLiteral("theme"), QStringLiteral("light_default")).toString(); }
void Settings::setTheme(const QString &v) { m_qs.setValue(QStringLiteral("theme"), v); }

bool Settings::useCentralServer() const { return boolValue("use_central_server", false); }
void Settings::setUseCentralServer(bool v) { m_qs.setValue(QStringLiteral("use_central_server"), v); }

QString Settings::serverHost() const { return m_qs.value(QStringLiteral("server_host"), QStringLiteral("127.0.0.1")).toString(); }
void Settings::setServerHost(const QString &v) { m_qs.setValue(QStringLiteral("server_host"), v); }

int Settings::serverPort() const { return m_qs.value(QStringLiteral("server_port"), DEFAULT_SERVER_PORT).toInt(); }
void Settings::setServerPort(int v) { m_qs.setValue(QStringLiteral("server_port"), v); }

QString Settings::downloadDir() const {
    const QString def = QDir::homePath() + QStringLiteral("/Downloads/LanWave");
    return m_qs.value(QStringLiteral("download_dir"), def).toString();
}
void Settings::setDownloadDir(const QString &v) { m_qs.setValue(QStringLiteral("download_dir"), v); }

bool Settings::readReceipts() const { return boolValue("read_receipts", true); }
void Settings::setReadReceipts(bool enabled) { m_qs.setValue("read_receipts", enabled); }
bool Settings::notifyOnMention() const { return boolValue("notify_on_mention", true); }
void Settings::setNotifyOnMention(bool v) { m_qs.setValue(QStringLiteral("notify_on_mention"), v); }
bool Settings::showUnreadBadges() const { return boolValue("show_unread_badges", true); }
void Settings::setShowUnreadBadges(bool v) { m_qs.setValue(QStringLiteral("show_unread_badges"), v); }

bool Settings::soundEnabled() const { return boolValue("sound_enabled", true); }
void Settings::setSoundEnabled(bool v) { m_qs.setValue(QStringLiteral("sound_enabled"), v); }
double Settings::soundVolume() const { return m_qs.value(QStringLiteral("sound_volume"), 70).toInt() / 100.0; }
void Settings::setSoundVolume(double v) {
    m_qs.setValue(QStringLiteral("sound_volume"), int(std::max(0.0, std::min(1.0, v)) * 100));
}

bool Settings::saveChatHistory() const { return boolValue("save_chat_history", true); }
void Settings::setSaveChatHistory(bool v) { m_qs.setValue(QStringLiteral("save_chat_history"), v); }

bool Settings::autoAwayEnabled() const { return boolValue("auto_away_enabled", true); }
void Settings::setAutoAwayEnabled(bool v) { m_qs.setValue(QStringLiteral("auto_away_enabled"), v); }
int Settings::autoAwayMinutes() const { return m_qs.value(QStringLiteral("auto_away_minutes"), 5).toInt(); }
void Settings::setAutoAwayMinutes(int v) { m_qs.setValue(QStringLiteral("auto_away_minutes"), v); }

QString Settings::networkInterfaceIp() const { return m_qs.value(QStringLiteral("network_interface_ip"), QString()).toString(); }
void Settings::setNetworkInterfaceIp(const QString &v) { m_qs.setValue(QStringLiteral("network_interface_ip"), v); }

QString Settings::language() const { return m_qs.value(QStringLiteral("language"), QStringLiteral("sr")).toString(); }
void Settings::setLanguage(const QString &v) { m_qs.setValue(QStringLiteral("language"), v.isEmpty() ? QStringLiteral("sr") : v); }

QString Settings::toggleHotkey() const { return m_qs.value(QStringLiteral("toggle_hotkey"), QStringLiteral("Ctrl+Shift+B")).toString(); }
void Settings::setToggleHotkey(const QString &v) { m_qs.setValue(QStringLiteral("toggle_hotkey"), v); }

QMap<QString, QString> Settings::blockedUsers() const {
    QMap<QString, QString> out;
    const QByteArray raw = m_qs.value(QStringLiteral("blocked_users_json"), QStringLiteral("{}")).toString().toUtf8();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return out;
    const QJsonObject o = doc.object();
    for (auto it = o.begin(); it != o.end(); ++it) out.insert(it.key(), it.value().toString());
    return out;
}

void Settings::setBlockedUsers(const QMap<QString, QString> &m) {
    QJsonObject o;
    for (auto it = m.begin(); it != m.end(); ++it) o.insert(it.key(), it.value());
    m_qs.setValue(QStringLiteral("blocked_users_json"),
                  QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
}

void Settings::sync() { m_qs.sync(); }

} // namespace bc
