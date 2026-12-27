#include "UserListWidget.h"
#include "Icons.h"
#include "../config/Constants.h"
#include "../config/Settings.h"
#include "../core/I18n.h"

#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QTextDocument>

namespace bc {

UserListWidget::UserListWidget(UserManager *um, const QString &selfNickname, const QString &selfAvatarB64,
                               QWidget *parent)
    : QListWidget(parent), m_um(um), m_selfNick(selfNickname), m_selfAvatar(selfAvatarB64) {
    m_favorites = settings().raw().value("favorite_users").toStringList();
    setObjectName("userList");
    setIconSize(QSize(36, 36));
    setMinimumWidth(212);
    setTextElideMode(Qt::ElideRight);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, &UserListWidget::showContextMenu);
    connect(this, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        const QString id = item->data(Qt::UserRole).toString();
        if (!id.isEmpty() && id != m_um->myClientId()) emit openPrivateChatRequested(id);
    });

    m_selfItem = new QListWidgetItem;
    m_selfItem->setData(Qt::UserRole, m_um->myClientId());
    addItem(m_selfItem);
    refreshSelfItem();

    connect(m_um, &UserManager::userJoined, this, &UserListWidget::refreshPeer);
    connect(m_um, &UserManager::userLeft, this, &UserListWidget::removePeer);
    connect(m_um, &UserManager::userUpdated, this, &UserListWidget::refreshPeer);
}

void UserListWidget::refreshSelfItem() {
    m_selfItem->setText(QStringLiteral("%1  (Ti)\n%2").arg(m_selfNick, trStatus(m_selfStatus)));
    QFont f = m_selfItem->font();
    f.setBold(true);
    m_selfItem->setFont(f);
    m_selfItem->setIcon(avatarIcon(m_selfAvatar, 36, m_selfActive, m_selfNick));
}

void UserListWidget::updateSelf(std::optional<QString> nickname, std::optional<QString> status,
                                std::optional<QString> avatarB64, std::optional<bool> windowActive) {
    if (nickname) m_selfNick = *nickname;
    if (status) m_selfStatus = *status;
    if (avatarB64) m_selfAvatar = *avatarB64;
    if (windowActive) m_selfActive = *windowActive;
    refreshSelfItem();
}

void UserListWidget::refreshPeer(const QString &clientId) {
    const Peer *peer = m_um->getPeer(clientId);
    if (!peer) return;
    QListWidgetItem *item = m_items.value(clientId, nullptr);
    if (!item) {
        item = new QListWidgetItem;
        item->setData(Qt::UserRole, clientId);
        if (isFavorite(clientId)) insertItem(1, item);
        else addItem(item);
        m_items.insert(clientId, item);
    }
    QString label = (isFavorite(clientId) ? QStringLiteral("★  ") : QString()) + peer->nickname;
    if (!peer->hostname.isEmpty()) label += QStringLiteral("  (%1)").arg(peer->hostname);
    label += QStringLiteral("\n%1").arg(trStatus(peer->status));
    if (peer->latencyMs >= 0) label += QStringLiteral("  [%1 ms]").arg(peer->latencyMs);
    if (isVerifiedFn(clientId)) label += "  ✓ provereno";
    if (isBlockedFn(clientId)) label += "  🚫";
    else if (isIgnoredFn(clientId)) label += "  🔇";
    item->setText(label);
    item->setToolTip(Qt::convertFromPlainText(label));
    item->setIcon(avatarIcon(peer->avatarB64, 36, peer->windowActive, peer->nickname));
}

void UserListWidget::toggleFavorite(const QString &id) {
    auto *item = m_items.value(id);
    if (!item) return;
    if (!m_favorites.removeAll(id)) m_favorites.append(id);
    settings().raw().setValue("favorite_users", m_favorites);
    const bool selected = item == currentItem();
    takeItem(row(item));
    insertItem(isFavorite(id) ? 1 : count(), item);
    if (selected) setCurrentItem(item);
    refreshPeer(id);
}

void UserListWidget::removePeer(const QString &clientId) {
    QListWidgetItem *item = m_items.take(clientId);
    if (item) delete takeItem(row(item));
}

QString UserListWidget::selectedClientId() const {
    QListWidgetItem *it = currentItem();
    return it ? it->data(Qt::UserRole).toString() : QString();
}

void UserListWidget::showContextMenu(const QPoint &pos) {
    QListWidgetItem *item = itemAt(pos);
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();

    if (id == m_um->myClientId()) {
        QMenu menu(this);
        menu.addAction(bc::tr("userlist.thats_you"))->setEnabled(false);
        menu.addSeparator();
        QAction *info = menu.addAction("ℹ️  " + bc::tr("userlist.my_info"));
        if (menu.exec(mapToGlobal(pos)) == info) emit showOwnInfoRequested();
        return;
    }

    const Peer *peer = m_um->getPeer(id);
    if (!peer) return;
    const bool ignored = isIgnoredFn(id), blocked = isBlockedFn(id);
    const QString peerNick = peer->nickname, peerIp = peer->ip;

    QMenu menu(this);
    QString hdr = QStringLiteral("%1  •  %2").arg(peer->nickname, peer->ip);
    if (!peer->osInfo.isEmpty()) hdr += "  •  " + peer->osInfo;
    menu.addAction(hdr)->setEnabled(false);
    menu.addSeparator();
    QAction *openChat = menu.addAction("💬  " + bc::tr("userlist.open_private_chat"));
    QAction *call = menu.addAction("📞  Pozovi");
    call->setEnabled(peer->canCall && peer->status != STATUS_OFFLINE && !blocked);
    auto *favorite = menu.addAction(isFavorite(id) ? "☆  Ukloni iz omiljenih" : "★  Dodaj u omiljene");
    QAction *ping = menu.addAction("📶  " + bc::tr("userlist.ping_user"));
    QAction *sendFile = menu.addAction("📎  " + bc::tr("userlist.send_file"));
    QAction *sendImage = menu.addAction("🖼️  " + bc::tr("userlist.send_image"));
    sendFile->setEnabled(peer->canReceiveFiles);
    sendImage->setEnabled(peer->canReceiveFiles);
    QAction *buzz = menu.addAction("🔔  " + bc::tr("userlist.send_buzz"));
    menu.addSeparator();
    QAction *info = menu.addAction("ℹ️  " + bc::tr("userlist.user_info"));
    QAction *ignore = menu.addAction(ignored ? "🔊  " + bc::tr("userlist.unignore") : "🔇  " + bc::tr("userlist.ignore"));
    QAction *block = menu.addAction(blocked ? "✅  " + bc::tr("userlist.unblock") : "🚫  " + bc::tr("userlist.block"));
    menu.addSeparator();
    QAction *copyIp = menu.addAction(bc::tr("userlist.copy_ip"));
    QAction *copyNick = menu.addAction(bc::tr("userlist.copy_nickname"));

    QAction *a = menu.exec(mapToGlobal(pos));
    if (!a) return;
    if (a == openChat) emit openPrivateChatRequested(id);
    else if (a == call) emit callRequested(id);
    else if (a == favorite) toggleFavorite(id);
    else if (a == ping) emit pingRequested(id);
    else if (a == sendFile) emit sendFileRequested(id);
    else if (a == sendImage) emit sendImageRequested(id);
    else if (a == buzz) emit sendBuzzRequested(id);
    else if (a == info) emit showInfoRequested(id);
    else if (a == ignore) emit toggleIgnoreRequested(id);
    else if (a == block) emit toggleBlockRequested(id);
    else if (a == copyIp) QApplication::clipboard()->setText(peerIp);
    else if (a == copyNick) QApplication::clipboard()->setText(peerNick);
}

} // namespace bc
