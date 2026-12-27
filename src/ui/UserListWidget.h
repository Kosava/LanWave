// Lista aktivnih korisnika sa avatarima, statusom i kontekstnim menijem.
#pragma once
#include "../core/UserManager.h"

#include <QHash>
#include <QListWidget>
#include <functional>
#include <optional>

namespace bc {
class UserListWidget : public QListWidget {
    Q_OBJECT
public:
    UserListWidget(UserManager *um, const QString &selfNickname = QString(),
                   const QString &selfAvatarB64 = QString(), QWidget *parent = nullptr);

    std::function<bool(const QString &)> isIgnoredFn = [](const QString &) { return false; };
    std::function<bool(const QString &)> isVerifiedFn = [](const QString &) { return false; };
    std::function<bool(const QString &)> isBlockedFn = [](const QString &) { return false; };

    void updateSelf(std::optional<QString> nickname = std::nullopt, std::optional<QString> status = std::nullopt,
                    std::optional<QString> avatarB64 = std::nullopt, std::optional<bool> windowActive = std::nullopt);
    bool isFavorite(const QString &id) const { return m_favorites.contains(id); }
    void toggleFavorite(const QString &id);
    void refreshPeer(const QString &clientId);
    QString selectedClientId() const;
    QListWidgetItem *itemFor(const QString &clientId) const { return m_items.value(clientId, nullptr); }
    QListWidgetItem *selfItem() const { return m_selfItem; }

signals:
    void pingRequested(const QString &clientId);
    void callRequested(const QString &clientId);
    void sendFileRequested(const QString &clientId);
    void sendImageRequested(const QString &clientId);
    void openPrivateChatRequested(const QString &clientId);
    void sendBuzzRequested(const QString &clientId);
    void showInfoRequested(const QString &clientId);
    void showOwnInfoRequested();
    void toggleIgnoreRequested(const QString &clientId);
    void toggleBlockRequested(const QString &clientId);

private:
    void refreshSelfItem();
    void removePeer(const QString &clientId);
    void showContextMenu(const QPoint &pos);

    UserManager *m_um;
    QHash<QString, QListWidgetItem *> m_items;
    QStringList m_favorites;
    QListWidgetItem *m_selfItem;
    QString m_selfNick, m_selfAvatar, m_selfStatus = QStringLiteral("online");
    bool m_selfActive = true;
};
} // namespace bc
