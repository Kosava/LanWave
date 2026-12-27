#include "MainWindow.h"
#include "GlobalSearchDialog.h"
#include "Icons.h"
#include "SettingsDialog.h"
#include "TextFormat.h"
#include "UserInfoDialog.h"
#include "../config/Constants.h"
#include "../core/I18n.h"
#include "../core/NetworkInterfaces.h"
#include "../core/P2PNetwork.h"
#include "../core/ServerClientNetwork.h"
#include "../core/SystemInfo.h"
#include "../core/ZipWriter.h"

#include <QApplication>
#include <QClipboard>
#include <QBuffer>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace bc {

using namespace textfmt;

static constexpr int MAX_WAITING_OFFERS = 5;       // po korisniku
static constexpr double BUZZ_COOLDOWN_S = 5;

static double nowSecs() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }
static QString isoNow() { return QDateTime::currentDateTime().toString(Qt::ISODate); }

// ======================================================================= ctor / dtor
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), m_s(settings()) {
    m_currentStatus = m_s.defaultStatus();
    i18n::setLanguage(m_s.language());

    applyWindowTitle();
    resize(1100, 700);
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint);

    const QString home = QDir::homePath() + "/.lanwave/";
    m_identity = Identity::load(home + "identity.pem");
    m_known = std::make_unique<KnownPeers>(home + "known_devices.json");
    m_um = std::make_unique<UserManager>(m_identity.id());
    m_network = createNetworkBackend();
    m_network->avatarB64 = loadAvatarB64();
    m_network->shareSystemInfo = m_s.shareSystemInfo();
    m_network->status = m_currentStatus;

    m_recv = new FileReceiver(m_s.downloadDir(), this);
    cleanupStaleVoiceTempDirs();
    const auto blocked = m_s.blockedUsers();
    for (auto it = blocked.begin(); it != blocked.end(); ++it) m_blocked.insert(it.key());

    m_history = std::make_unique<ChatHistoryManager>(QDir::homePath() + "/.lanwave/chat_history.db");
    m_plugins = std::make_unique<PluginManager>(this);

    buildUi();
    wireNetworkSignals();
    setupCalls();
    loadTheme();
    m_plugins->discoverAndLoad();

    m_network->start();

    setupTray();
    setupAutoAway();

    m_hotkey = new GlobalHotkey(this);
    connect(m_hotkey, &GlobalHotkey::activated, this, &MainWindow::toggleWindowVisibility);
    applyGlobalHotkey();
}

MainWindow::~MainWindow() {
    if (qApp) qApp->removeEventFilter(this);
    m_plugins.reset();
    if (m_network) m_network->stop();
}

void MainWindow::applyWindowTitle() {
    const QString t = QStringLiteral("%1 %2 — %3").arg(APP_NAME, APP_VERSION, m_s.nickname());
    setWindowTitle(t);
    if (m_titleBar) m_titleBar->setTitle(t);
}

void MainWindow::applyGlobalHotkey() { m_hotkey->start(m_s.toggleHotkey()); }

INetwork *MainWindow::createNetworkBackend() {
    if (m_s.useCentralServer())
        return new ServerClientNetwork(m_um.get(), m_identity, m_s.nickname(),
                                       {m_s.serverHost(), m_s.serverId(), m_s.serverInvite(), m_s.serverPort()}, this);
    QString broadcast;
    const QString ip = m_s.networkInterfaceIp();
    if (!ip.isEmpty()) {
        NetIface f;
        if (findInterfaceByIp(ip, &f)) broadcast = f.broadcast;
    }
    return new P2PNetwork(m_um.get(), m_identity, m_s.nickname(), broadcast, this);
}

QString MainWindow::loadAvatarB64() const {
    const QString path = m_s.avatarPath();
    if (path.isEmpty() || !QFileInfo(path).isFile()) return QString();
    QPixmap pix(path);
    if (pix.isNull()) return QString();
    if (pix.width() > AVATAR_MAX_DIM || pix.height() > AVATAR_MAX_DIM)
        pix = pix.scaled(AVATAR_MAX_DIM, AVATAR_MAX_DIM, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    pix.save(&buf, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

QString MainWindow::displayNameFor(const QString &clientId) const {
    const Peer *p = m_um->getPeer(clientId);
    if (p) return p->nickname;
    return clientId.size() > 16 ? clientId.left(8) + "…" : clientId;
}

// ======================================================================= UI
void MainWindow::buildUi() {
    buildMenu();
    buildToolbar();

    m_titleBar = new CustomTitleBar(this, windowTitle());
    auto *menuContainer = new QWidget;
    auto *ml = new QVBoxLayout(menuContainer);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(0);
    ml->addWidget(m_titleBar);
    ml->addWidget(menuBar());
    setMenuWidget(menuContainer);

    m_tabs = new ChatTabWidget(MAIN_CHANNEL, m_um->myClientId());
    connect(m_tabs, &ChatTabWidget::messageVisible, this, [this](const QString &sender, const QString &channel, const QString &id) {
        if (m_s.readReceipts() && !m_ignored.contains(sender) && !m_blocked.contains(sender))
            m_network->sendReceipt(sender, channel, id, true);
    });
    connect(m_tabs, &ChatTabWidget::messageSubmitted, this, &MainWindow::onChannelMessageSubmitted);
    connect(m_tabs, &ChatTabWidget::privateMessageSubmitted, this, &MainWindow::onPrivateMessageSubmitted);
    connect(m_tabs, &ChatTabWidget::attachmentsRequested, this, &MainWindow::sendAttachments, Qt::QueuedConnection);
    connect(m_tabs, &ChatTabWidget::fileSendRequested, this, &MainWindow::onFileSendRequested);
    connect(m_tabs, &ChatTabWidget::imageSendRequested, this, &MainWindow::onImageSendRequested);
    connect(m_tabs, &ChatTabWidget::voiceMessageReady, this, &MainWindow::onVoiceMessageReady);
    connect(m_tabs, &ChatTabWidget::voiceRecordingFailed, this, [this](const QString &m) { statusBar()->showMessage(m, 4000); });
    connect(m_tabs, &ChatTabWidget::channelClearRequested, this, [this](const QString &n) { m_history->clearChannel(n); });
    connect(m_tabs, &ChatTabWidget::privateClearRequested, this, [this](const QString &n) { m_history->clearPrivate(n); });
    connect(m_tabs, &ChatTabWidget::channelReactionRequested, this, [this](const QString &ch, const QString &id, const QString &e) {
        if (auto *r = m_tabs->getChannel(ch)) {
            r->toggleReaction(id, e, m_um->myClientId());
            persistMarks(r, "channel", ch, id);
        }
        m_network->sendChannelReaction(ch, id, e);
    });
    connect(m_tabs, &ChatTabWidget::privateReactionRequested, this, [this](const QString &cid, const QString &id, const QString &e) {
        if (m_blocked.contains(cid)) return;
        if (auto *r = m_tabs->getPrivateChat(cid)) {
            r->toggleReaction(id, e, m_um->myClientId());
            persistMarks(r, "private", cid, id);
        }
        m_network->sendPrivateReaction(cid, id, e);
    });
    connect(m_tabs, &ChatTabWidget::channelEditRequested, this,
            [this](const QString &ch, const QString &id, const QString &t) {
        persistEdit("channel", ch, id, m_um->myClientId(), t);
        m_network->sendChannelEdit(ch, id, t);
    });
    connect(m_tabs, &ChatTabWidget::privateEditRequested, this, [this](const QString &cid, const QString &id, const QString &t) {
        persistEdit("private", cid, id, m_um->myClientId(), t);
        if (!m_blocked.contains(cid)) m_network->sendPrivateEdit(cid, id, t);
    });
    connect(m_tabs, &ChatTabWidget::channelDeleteRequested, this,
            [this](const QString &ch, const QString &id) {
        persistDelete("channel", ch, id, m_um->myClientId());
        m_network->sendChannelDelete(ch, id);
    });
    connect(m_tabs, &ChatTabWidget::privateDeleteRequested, this, [this](const QString &cid, const QString &id) {
        persistDelete("private", cid, id, m_um->myClientId());
        if (!m_blocked.contains(cid)) m_network->sendPrivateDelete(cid, id);
    });
    connect(m_tabs, &ChatTabWidget::channelPinRequested, this, [this](const QString &ch, const QString &id, bool p) {
        if (auto *r = m_tabs->getChannel(ch)) {
            r->togglePin(id, p);
            persistMarks(r, "channel", ch, id);
        }
        m_network->sendChannelPin(ch, id, p);
    });
    connect(m_tabs, &ChatTabWidget::privatePinRequested, this, [this](const QString &cid, const QString &id, bool p) {
        if (m_blocked.contains(cid)) return;
        if (auto *r = m_tabs->getPrivateChat(cid)) {
            r->togglePin(id, p);
            persistMarks(r, "private", cid, id);
        }
        m_network->sendPrivatePin(cid, id, p);
    });
    connect(m_tabs, &ChatTabWidget::channelTypingRequested, this, [this](const QString &ch) { m_network->sendChannelTyping(ch); });
    connect(m_tabs, &ChatTabWidget::privateTypingRequested, this, [this](const QString &cid) {
        if (!m_blocked.contains(cid)) m_network->sendPrivateTyping(cid);
    });
    setCentralWidget(m_tabs);
    if (m_s.saveChatHistory()) replayChannelHistory(m_tabs->mainRoom(), MAIN_CHANNEL);

    m_userList = new UserListWidget(m_um.get(), m_s.nickname(), loadAvatarB64());
    connect(m_userList, &UserListWidget::pingRequested, this, &MainWindow::pingUser);
    connect(m_userList, &UserListWidget::sendFileRequested, this, &MainWindow::onFileSendRequested);
    connect(m_userList, &UserListWidget::sendImageRequested, this, &MainWindow::onImageSendRequested);
    connect(m_userList, &UserListWidget::callRequested, this, &MainWindow::startCall);
    connect(m_userList, &UserListWidget::openPrivateChatRequested, this, &MainWindow::openPrivateChat);
    connect(m_userList, &UserListWidget::sendBuzzRequested, this, &MainWindow::sendBuzz);
    connect(m_userList, &UserListWidget::showInfoRequested, this, &MainWindow::showUserInfo);
    connect(m_userList, &UserListWidget::showOwnInfoRequested, this, &MainWindow::showOwnInfo);
    connect(m_userList, &UserListWidget::toggleIgnoreRequested, this, &MainWindow::toggleIgnoreUser);
    connect(m_userList, &UserListWidget::toggleBlockRequested, this, &MainWindow::toggleBlockUser);
    m_userList->isIgnoredFn = [this](const QString &id) { return m_ignored.contains(id); };
    m_userList->isVerifiedFn = [this](const QString &id) { return m_known->isVerified(id); };
    m_userList->isBlockedFn = [this](const QString &id) { return m_blocked.contains(id); };

    auto *panel = new QWidget;
    auto *pl = new QVBoxLayout(panel);
    panel->setObjectName("peoplePanel");
    pl->setContentsMargins(12, 10, 12, 8);
    pl->setSpacing(4);
    auto *header = new QHBoxLayout;
    header->addWidget(new QLabel("<b>Korisnici</b>"));
    auto *count = new QLabel;
    count->setObjectName("peopleCount");
    auto updateCount = [this, count] { count->setText(QString::number(m_userList->count())); };
    connect(m_userList->model(), &QAbstractItemModel::rowsInserted, count, updateCount);
    connect(m_userList->model(), &QAbstractItemModel::rowsRemoved, count, updateCount);
    updateCount();
    header->addWidget(count);
    header->addStretch(1);
    auto *refresh = new QToolButton;
    refresh->setIcon(QIcon(":/icons/refresh.svg"));
    refresh->setToolTip("Osveži listu korisnika (ponovo pošalji broadcast/HELLO)");
    connect(refresh, &QToolButton::clicked, this, &MainWindow::refreshUserDiscovery);
    header->addWidget(refresh);
    pl->addLayout(header);
    pl->addWidget(m_userList);

    auto *dock = new QDockWidget("Korisnici", this);
    dock->setObjectName("userListDock");
    dock->setTitleBarWidget(new QWidget);
    dock->setWidget(panel);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    m_board = new MessageBoardWidget(QDir::homePath() + "/.lanwave/message_board.json", m_s.nickname());
    connect(m_board, &MessageBoardWidget::postCreated, this, [this](const QJsonObject &p) { m_network->postToBoard(p); });
    const int boardIdx = m_tabs->addTab(m_board, "📌 Oglasna tabla");
    m_tabs->tabBar()->setTabButton(boardIdx, QTabBar::RightSide, nullptr);

    statusBar()->showMessage("Spreman.");
    statusBar()->setSizeGripEnabled(true);
}

void MainWindow::buildMenu() {
    QMenuBar *mb = menuBar();

    QMenu *file = mb->addMenu(bc::tr("menu.file"));
    auto addAct = [this](QMenu *m, const QString &text, auto slot) {
        QAction *a = new QAction(text, this);
        connect(a, &QAction::triggered, this, slot);
        m->addAction(a);
        return a;
    };
    addAct(file, bc::tr("menu.export_board_txt"), [this] { exportBoard("txt"); });
    addAct(file, bc::tr("menu.export_board_html"), [this] { exportBoard("html"); });
    file->addSeparator();
    addAct(file, bc::tr("menu.export_chat_txt"), [this] { exportCurrentChat("txt"); });
    addAct(file, bc::tr("menu.export_chat_html"), [this] { exportCurrentChat("html"); });
    file->addSeparator();
    addAct(file, bc::tr("menu.exit"), [this] { close(); });

    QMenu *view = mb->addMenu(bc::tr("menu.view"));
    addAct(view, bc::tr("menu.new_channel"), [this] { createNewChannel(); });
    QAction *gs = addAct(view, bc::tr("menu.global_search"), [this] { openGlobalSearch(); });
    gs->setShortcut(QKeySequence("Ctrl+Shift+F"));
    auto *gallery = addAct(view, "Galerija razgovora", [this] {
        if (auto *room = qobject_cast<ChatRoomWidget *>(m_tabs->currentWidget())) room->openGallery();
        else statusBar()->showMessage("Prvo izaberi razgovor.", 3000);
    });
    gallery->setShortcut(QKeySequence("Ctrl+G"));

    QMenu *themeMenu = mb->addMenu(bc::tr("menu.themes"));
    auto *group = new QActionGroup(this);
    group->setExclusive(true);
    for (const QString &name : m_themes.availableThemes()) {
        auto *a = new QAction(name, this);
        a->setCheckable(true);
        a->setChecked(name == m_s.theme());
        connect(a, &QAction::triggered, this, [this, name] { changeTheme(name); });
        group->addAction(a);
        themeMenu->addAction(a);
    }

    QMenu *net = mb->addMenu(bc::tr("menu.network"));
    m_hostAction = addAct(net, bc::tr("menu.host_session_start"), [this] { toggleHostSession(); });
    addAct(net, bc::tr("menu.settings"), [this] { openSettings(); });

    QMenu *pl = mb->addMenu(bc::tr("menu.plugins"));
    addAct(pl, bc::tr("menu.show_plugins"), [this] { showPluginsInfo(); });
    addAct(pl, bc::tr("menu.reload_plugins"), [this] { reloadPlugins(); });

    QMenu *help = mb->addMenu(bc::tr("menu.help"));
    addAct(help, bc::tr("menu.about"), [this] { showAbout(); });
}

void MainWindow::buildToolbar() {
    auto *tb = new QToolBar(bc::tr("toolbar.title"), this);
    tb->setMovable(false);
    menuBar()->setCornerWidget(tb, Qt::TopRightCorner);
    tb->setObjectName("presenceBar");
    tb->addWidget(new QLabel(QStringLiteral(" %1: ").arg(bc::tr("toolbar.status_label"))));
    m_statusCombo = new QComboBox;
    for (const QString &s : {STATUS_ONLINE, STATUS_AWAY, STATUS_BUSY, STATUS_OFFLINE}) m_statusCombo->addItem(statusDotIcon(s), trStatus(s), s);
    const int idx = m_statusCombo->findData(m_currentStatus);
    if (idx >= 0) m_statusCombo->setCurrentIndex(idx);
    connect(m_statusCombo, &QComboBox::currentIndexChanged, this, &MainWindow::onStatusChanged);
    tb->addWidget(m_statusCombo);
    auto *settingsAct = new QAction(QStringLiteral("⚙ %1").arg(bc::tr("menu.settings")), this);
    connect(settingsAct, &QAction::triggered, this, &MainWindow::openSettings);
    tb->addAction(settingsAct);
}

// ======================================================================= tray
void MainWindow::setupTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        m_tray = nullptr;
        return;
    }
    m_tray = new QSystemTrayIcon(this);
    m_tray->setToolTip(APP_NAME);
    updateTrayIcon();

    auto *menu = new QMenu(this);
    m_trayToggle = menu->addAction(bc::tr("tray.hide_window"));
    connect(m_trayToggle, &QAction::triggered, this, &MainWindow::toggleWindowVisibility);
    menu->addSeparator();
    QMenu *sm = menu->addMenu(bc::tr("tray.change_status"));
    m_trayGroup = new QActionGroup(this);
    m_trayGroup->setExclusive(true);
    for (const QString &s : {STATUS_ONLINE, STATUS_AWAY, STATUS_BUSY, STATUS_OFFLINE}) {
        QAction *a = sm->addAction(trStatus(s));
        a->setCheckable(true);
        a->setChecked(s == m_currentStatus);
        connect(a, &QAction::triggered, this, [this, s] {
            const int i = m_statusCombo->findData(s);
            if (i >= 0) m_statusCombo->setCurrentIndex(i);
        });
        m_trayGroup->addAction(a);
        m_trayStatus.insert(s, a);
    }
    menu->addSeparator();
    connect(menu->addAction(bc::tr("menu.exit")), &QAction::triggered, this, &MainWindow::close);
    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) toggleWindowVisibility();
    });
    connect(m_tray, &QSystemTrayIcon::messageClicked, this, &MainWindow::showAndRaise);
    m_tray->show();
}

void MainWindow::updateTrayIcon() {
    if (!m_tray) return;
    m_tray->setIcon(statusDotIcon(m_currentStatus, 32));
    m_tray->setToolTip(QStringLiteral("%1 — %2").arg(APP_NAME, trStatus(m_currentStatus)));
    if (QAction *a = m_trayStatus.value(m_currentStatus, nullptr)) a->setChecked(true);
}

void MainWindow::toggleWindowVisibility() {
    if (isVisible() && !isMinimized()) {
        hide();
        if (m_trayToggle) m_trayToggle->setText(bc::tr("tray.show_window"));
    } else {
        showAndRaise();
    }
}

void MainWindow::showAndRaise() {
    if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    activateWindow();
    raise();
    if (m_trayToggle) m_trayToggle->setText(bc::tr("tray.hide_window"));
}

void MainWindow::showNotification(const QString &title, const QString &text) {
    if (m_tray) m_tray->showMessage(title, text, QSystemTrayIcon::Information, 4000);
}

// ======================================================================= network wiring
void MainWindow::wireNetworkSignals() {
    INetwork *n = m_network;
    connect(n, &INetwork::receiptReceived, this, [this](const QString &sender, const QString &channel,
                                                        const QString &id, bool read) {
        if (m_blocked.contains(sender) || m_ignored.contains(sender)) return;
        auto *room = channel.isEmpty() ? m_tabs->getPrivateChat(sender) : m_tabs->getChannel(channel);
        if (room) room->applyReceipt(sender, id, read);
    });
    connect(n, &INetwork::chatMessageReceived, this, &MainWindow::onChatMessageReceived);
    connect(n, &INetwork::privateMessageReceived, this, &MainWindow::onPrivateMessageReceived);
    connect(n, &INetwork::reactionReceived, this, &MainWindow::onReactionReceived);
    connect(n, &INetwork::pinReceived, this, &MainWindow::onPinReceived);
    connect(n, &INetwork::editReceived, this, &MainWindow::onEditReceived);
    connect(n, &INetwork::deleteReceived, this, &MainWindow::onDeleteReceived);
    connect(n, &INetwork::typingReceived, this, &MainWindow::onTypingReceived);
    connect(n, &INetwork::pongReceived, this, &MainWindow::onPongReceived);
    connect(n, &INetwork::buzzReceived, this, &MainWindow::onBuzzReceived);
    connect(n, &INetwork::fileOfferReceived, this, &MainWindow::onFileOfferReceived);
    connect(n, &INetwork::fileResponseReceived, this, &MainWindow::onFileResponseReceived);
    connect(n, &INetwork::fileStreamReceived, m_recv, &FileReceiver::accept);
    connect(n, &INetwork::connectionStateChanged, this, [this](bool connected) {
        if (connected && !m_s.serverInvite().isEmpty()) m_s.setServerKey(m_s.serverId(), QString());   // više nije potrebna
    });
    connect(n, &INetwork::boardPostReceived, this, [this](const QJsonObject &p) { m_board->addPost(p); });
    connect(n, &INetwork::boardSyncReceived, this, [this](const QJsonArray &a) { m_board->syncPosts(a); });
    auto *waiting = new QLabel;
    waiting->hide();
    statusBar()->addPermanentWidget(waiting);
    connect(n, &INetwork::pendingChanged, waiting, [waiting](int count) {
        waiting->setText(QStringLiteral("Na čekanju: %1").arg(count));
        waiting->setToolTip("Slanje se ponavlja kada veza bude dostupna.");
        waiting->setVisible(count > 0);
    });
    connect(n, &INetwork::networkError, this, [this](const QString &m) { statusBar()->showMessage(m, 5000); });

    connect(m_um.get(), &UserManager::userJoined, this, &MainWindow::onUserJoined);
    connect(m_um.get(), &UserManager::userUpdated, this, &MainWindow::checkNickname);
    connect(m_um.get(), &UserManager::userLeft, this, &MainWindow::onUserLeft);

    connect(m_recv, &FileReceiver::transferStarted, this, &MainWindow::onFileTransferStarted);
    connect(m_recv, &FileReceiver::progress, this, &MainWindow::onFileTransferProgress);
    connect(m_recv, &FileReceiver::transferFailed, this, [this](const QString &tid, const QString &msg) {
        m_pendingOffers.remove(tid);
        statusBar()->showMessage(QStringLiteral("Prijem fajla nije uspeo: %1").arg(msg), 8000);
    });
    connect(m_recv, &FileReceiver::finished, this, &MainWindow::onFileTransferFinished);
}

// ======================================================================= pozivi
void MainWindow::setupCalls() {
    m_calls = new CallManager(m_network, this);
    m_calls->isAllowedFn = [this](const QString &id) { return !m_blocked.contains(id) && !m_ignored.contains(id) && m_um->getPeer(id); };
    m_callWindow = new CallWindow(m_calls, [this](const QString &id) { return displayNameFor(id); }, this);
    m_callWindow->ring = [this] { m_sound.playBuzz(); };
    connect(m_calls, &CallManager::stateChanged, this, [this] {
        if (m_calls->state() == CallManager::State::Incoming)
            showNotification("Dolazni poziv", QStringLiteral("%1 te zove.").arg(displayNameFor(m_calls->peerId())));
    });
    connect(m_calls, &CallManager::ended, this, [this](const QString &peer, const QString &text, bool missed) {
        statusBar()->showMessage(text, 5000);
        if (!missed) return;
        const QString name = displayNameFor(peer);
        m_tabs->mainRoom()->appendMessage("Sistem", QStringLiteral("Propušten poziv: %1.").arg(name), false, true);
        showNotification("Propušten poziv", name);
    });
}

void MainWindow::startCall(const QString &clientId) {
    const Peer *p = m_um->getPeer(clientId);
    if (!p || p->status == STATUS_OFFLINE) statusBar()->showMessage("Korisnik nije dostupan.", 5000);
    else if (!p->canCall) statusBar()->showMessage("Korisnikov program ne podržava pozive.", 5000);
    else if (!m_calls->call(clientId)) statusBar()->showMessage("Poziv trenutno nije moguć.", 5000);
}

// ======================================================================= messages
ChatRoomWidget *MainWindow::roomFor(const QString &channel, const QString &senderId) const {
    return channel.isEmpty() ? m_tabs->getPrivateChat(senderId) : m_tabs->getChannel(channel);
}

void MainWindow::onChannelMessageSubmitted(const QString &channel, const QString &text) {
    if (tryHandleCommand(text, channel)) return;
    const QString id = m_network->sendChatMessage(channel, text);
    ChatRoomWidget *room = m_tabs->getChannel(channel);
    if (id.isEmpty()) {
        if (room) room->inputEdit()->insertPlainText(text);
        return;
    }
    const QString myId = m_um->myClientId();
    if (!room) return;
    if (text.startsWith("/me ")) {
        room->appendAction(m_s.nickname(), text.mid(4), QDateTime(), id, myId);
        persistEntry("channel", channel, channel, id, myId, m_s.nickname(), text.mid(4), true, "action");
    } else {
        room->appendMessage(m_s.nickname(), text, true, false, QDateTime(), id, myId);
        persistEntry("channel", channel, channel, id, myId, m_s.nickname(), text, true);
    }
}

void MainWindow::onChatMessageReceived(const QString &channel, const QString &senderId, const QString &text,
                                       const QString &messageId) {
    if (m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    const QString author = displayNameFor(senderId);
    ChatRoomWidget *room = getOrCreateChannel(channel);
    if (alreadyReceived(room, "channel", channel, messageId, senderId, channel)) return;
    if (text.startsWith("/me ")) {
        room->appendAction(author, text.mid(4), QDateTime(), messageId, senderId);
        persistEntry("channel", channel, channel, messageId, senderId, author, text.mid(4), false, "action");
    } else {
        room->appendMessage(author, text, false, false, QDateTime(), messageId, senderId);
        persistEntry("channel", channel, channel, messageId, senderId, author, text, false);
    }
    if (!messageId.isEmpty()) {
        m_network->sendReceipt(senderId, channel, messageId, false);
        if (m_s.readReceipts()) room->trackRead(messageId);
    }
    m_plugins->dispatchMessageReceived(channel, senderId, text);

    const bool me = textMentionsMe(text), all = textMentionsEveryone(text);
    const bool mentioned = me || all;
    if (m_s.showUnreadBadges()) maybeMarkUnread(room, mentioned);
    if (mentioned) {
        m_sound.playMention();
        if (me) notifyMessage(senderId, QStringLiteral("%1 te je pomenuo u #%2").arg(author, channel), text, true);
        else notifyMessage(senderId, QStringLiteral("%1 je pomenuo SVE (@everyone) u #%2").arg(author, channel), text, true);
    } else {
        if (!isFocusedOnRoom(room)) m_sound.playMessage();
        notifyMessage(senderId, QStringLiteral("%1 u #%2").arg(author, channel), text);
    }
}

bool MainWindow::textMentionsMe(const QString &text) const {
    if (!m_s.notifyOnMention()) return false;
    const QRegularExpression re(QStringLiteral("(?<![\\w])@%1(?![\\w])").arg(QRegularExpression::escape(m_s.nickname())),
                                QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return re.match(text).hasMatch();
}

bool MainWindow::textMentionsEveryone(const QString &text) const {
    if (!m_s.notifyOnMention()) return false;
    return textfmt::textMentionsEveryone(text);
}

bool MainWindow::isFocusedOnRoom(ChatRoomWidget *room) const {
    return isActiveWindow() && m_tabs->currentWidget() == room;
}

void MainWindow::maybeMarkUnread(ChatRoomWidget *room, bool mentioned) {
    if (!isFocusedOnRoom(room)) m_tabs->markUnread(room, mentioned);
}

void MainWindow::notifyMessage(const QString &senderId, const QString &title, const QString &text, bool force) {
    if (!m_tray || (!force && isActiveWindow())) return;
    const auto *peer = m_um->getPeer(senderId);
    const auto avatar = avatarIcon(peer ? peer->avatarB64 : QString(), 64, std::nullopt, displayNameFor(senderId));
    m_tray->showMessage(title, notificationPreview(text), avatar, 5000);
}

void MainWindow::onPrivateMessageSubmitted(const QString &targetId, const QString &text) {
    if (tryHandleCommand(text, QString(), targetId)) return;
    if (m_blocked.contains(targetId)) {
        if (auto *r = m_tabs->getPrivateChat(targetId))
            r->appendMessage("Sistem", "Ne možeš slati poruke blokiranom korisniku.", false, true);
        return;
    }
    const QString id = m_network->sendPrivateMessage(targetId, text);
    ChatRoomWidget *room = m_tabs->getPrivateChat(targetId);
    if (id.isEmpty()) {
        if (room) room->inputEdit()->insertPlainText(text);
        return;
    }
    const QString myId = m_um->myClientId();
    if (!room) return;
    const QString display = displayNameFor(targetId);
    if (text.startsWith("/me ")) {
        room->appendAction(m_s.nickname(), text.mid(4), QDateTime(), id, myId);
        persistEntry("private", targetId, display, id, myId, m_s.nickname(), text.mid(4), true, "action");
    } else {
        room->appendMessage(m_s.nickname(), text, true, false, QDateTime(), id, myId);
        persistEntry("private", targetId, display, id, myId, m_s.nickname(), text, true);
    }
}

void MainWindow::onPrivateMessageReceived(const QString &senderId, const QString &text, const QString &messageId) {
    if (m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    const QString display = displayNameFor(senderId);
    ChatRoomWidget *room = getOrCreatePrivateRoom(senderId, display, false);
    if (alreadyReceived(room, "private", senderId, messageId, senderId, QString())) return;
    if (text.startsWith("/me ")) {
        room->appendAction(display, text.mid(4), QDateTime(), messageId, senderId);
        persistEntry("private", senderId, display, messageId, senderId, display, text.mid(4), false, "action");
    } else {
        room->appendMessage(display, text, false, false, QDateTime(), messageId, senderId);
        persistEntry("private", senderId, display, messageId, senderId, display, text, false);
    }
    if (!messageId.isEmpty()) {
        m_network->sendReceipt(senderId, QString(), messageId, false);
        if (m_s.readReceipts()) room->trackRead(messageId);
    }
    m_plugins->dispatchPrivateMessage(senderId, text);
    if (m_s.showUnreadBadges()) maybeMarkUnread(room, true);
    if (!isFocusedOnRoom(room)) m_sound.playMention();
    notifyMessage(senderId, QStringLiteral("Privatna poruka od %1").arg(display), text);
}

static QString scopeOf(const QString &channel) { return channel.isEmpty() ? QStringLiteral("private") : QStringLiteral("channel"); }

void MainWindow::onReactionReceived(const QString &senderId, const QString &channel, const QString &messageId, const QString &emoji) {
    if (m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    if (auto *r = roomFor(channel, senderId)) {
        r->toggleReaction(messageId, emoji, senderId);
        persistMarks(r, scopeOf(channel), channel.isEmpty() ? senderId : channel, messageId);
    }
}

void MainWindow::onPinReceived(const QString &senderId, const QString &channel, const QString &messageId, bool pinned) {
    if (m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    if (auto *r = roomFor(channel, senderId)) {
        r->togglePin(messageId, pinned);
        persistMarks(r, scopeOf(channel), channel.isEmpty() ? senderId : channel, messageId);
    }
}

void MainWindow::onEditReceived(const QString &senderId, const QString &channel, const QString &messageId, const QString &text) {
    if (senderId.isEmpty() || m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    if (auto *r = roomFor(channel, senderId)) r->editMessage(messageId, text, senderId);
    persistEdit(scopeOf(channel), channel.isEmpty() ? senderId : channel, messageId, senderId, text);
}

void MainWindow::onDeleteReceived(const QString &senderId, const QString &channel, const QString &messageId) {
    if (senderId.isEmpty() || m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    if (auto *r = roomFor(channel, senderId)) r->deleteMessage(messageId, senderId);
    persistDelete(scopeOf(channel), channel.isEmpty() ? senderId : channel, messageId, senderId);
}

void MainWindow::onTypingReceived(const QString &senderId, const QString &channel) {
    if (m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    if (auto *r = roomFor(channel, senderId)) r->showTypingIndicator(displayNameFor(senderId));
}

// ======================================================================= history
ChatRoomWidget *MainWindow::getOrCreateChannel(const QString &name) {
    if (ChatRoomWidget *e = m_tabs->getChannel(name)) return e;
    ChatRoomWidget *room = m_tabs->addChannel(name);
    if (m_s.saveChatHistory()) replayChannelHistory(room, name);
    return room;
}

ChatRoomWidget *MainWindow::getOrCreatePrivateRoom(const QString &clientId, const QString &displayName, bool switchTo) {
    if (ChatRoomWidget *e = m_tabs->getPrivateChat(clientId)) {
        if (switchTo) m_tabs->setCurrentWidget(e);
        return e;
    }
    ChatRoomWidget *room = m_tabs->getOrCreatePrivateChat(clientId, displayName, switchTo);
    if (m_s.saveChatHistory()) replayPrivateHistory(room, clientId);
    return room;
}

void MainWindow::replayChannelHistory(ChatRoomWidget *room, const QString &name) {
    for (const auto &v : m_history->channelMessages(name)) renderHistoryEntry(room, v.toObject());
}

void MainWindow::replayPrivateHistory(ChatRoomWidget *room, const QString &clientId) {
    for (const auto &v : m_history->privateMessages(clientId)) renderHistoryEntry(room, v.toObject());
}

void MainWindow::renderHistoryEntry(ChatRoomWidget *room, const QJsonObject &e) {
    const QString kind = e.value("kind").toString("message");
    const QString author = e.value("author").toString("?");
    const QString text = e.value("text").toString();
    const bool isSelf = e.value("is_self").toBool();
    QDateTime ts;
    if (!e.value("timestamp").toString().isEmpty()) ts = QDateTime::fromString(e.value("timestamp").toString(), Qt::ISODate);
    const QString mid = e.value("mid").toString(), sender = e.value("sender").toString();
    QString id;
    if (kind == "action") id = room->appendAction(author, text, ts, mid, sender);
    else if (kind == "image") id = room->appendImageMessage(author, e.value("path").toString(), text, isSelf, ts, mid, sender);
    else if (kind == "voice") id = room->appendVoiceMessage(author, e.value("path").toString(), e.value("duration_ms").toInt(), isSelf, ts, mid, sender);
    else id = room->appendMessage(author, text, isSelf, false, ts, mid, sender);
    room->restoreState(id, e);
}

void MainWindow::persistEntry(const QString &scope, const QString &key, const QString &displayName, const QString &id,
                              const QString &senderId, const QString &author, const QString &text, bool isSelf,
                              const QString &kind, const QString &path, const QJsonObject &extra) {
    if (!m_s.saveChatHistory()) return;
    QJsonObject e{{"author", author}, {"text", text}, {"is_self", isSelf}, {"kind", kind}, {"timestamp", isoNow()},
                  {"mid", id}, {"sender", senderId}};
    if (!path.isNull()) e["path"] = path;
    for (auto it = extra.begin(); it != extra.end(); ++it) e[it.key()] = it.value();
    m_history->append(scope, key, displayName, e);
}

void MainWindow::persistEdit(const QString &scope, const QString &key, const QString &id, const QString &sender, const QString &text) {
    m_history->patch(scope, key, id, {{"text", text}, {"edited", true}}, sender);
}

void MainWindow::persistDelete(const QString &scope, const QString &key, const QString &id, const QString &sender) {
    m_history->patch(scope, key, id, {{"text", ""}, {"deleted", true}, {"path", QJsonValue::Null},
                                      {"pinned", QJsonValue::Null}, {"reactions", QJsonValue::Null}}, sender);
}

void MainWindow::persistMarks(ChatRoomWidget *room, const QString &scope, const QString &key, const QString &id) {
    if (!room->hasMessage(id)) return;
    m_history->patch(scope, key, id, {{"pinned", room->registry().value(id).pinned}, {"reactions", room->reactionsToJson(id)}});
}

// Poruka se šalje ponovo dok ne stigne potvrda. Duplikat se ne prikazuje, ali se autoru potvrđuje.
bool MainWindow::alreadyReceived(ChatRoomWidget *room, const QString &scope, const QString &key, const QString &id,
                                 const QString &sender, const QString &channel) {
    if (!room->hasMessage(id) && !m_history->contains(scope, key, id)) return false;
    if (!room->hasMessage(id) || room->registry().value(id).senderId == sender) m_network->sendReceipt(sender, channel, id, false);
    return true;
}

void MainWindow::clearAllChatHistory() {
    m_history->clearAll();
    for (const QString &n : m_tabs->channelNames()) m_tabs->getChannel(n)->clearConversation();
    for (const QString &id : m_tabs->privateIds()) m_tabs->getPrivateChat(id)->clearConversation();
    statusBar()->showMessage("Sačuvana istorija obrisana.", 4000);
}

// ======================================================================= slash commands
const Peer *MainWindow::findPeerByName(const QString &name) const {
    const QString n = name.trimmed().toLower();
    if (n.isEmpty()) return nullptr;
    static thread_local QList<Peer> snapshot;
    snapshot = m_um->allPeers();
    for (const Peer &p : std::as_const(snapshot))
        if (p.nickname.toLower() == n) return &p;
    for (const Peer &p : std::as_const(snapshot))
        if (p.nickname.toLower().startsWith(n)) return &p;
    return nullptr;
}

bool MainWindow::tryHandleCommand(const QString &text, const QString &channel, const QString &targetId) {
    if (!text.startsWith('/') || text.startsWith("/me ")) return false;
    ChatRoomWidget *room = !channel.isEmpty() ? m_tabs->getChannel(channel) : m_tabs->getPrivateChat(targetId);
    auto sys = [room](const QString &m) {
        if (room) room->appendMessage("Sistem", m, false, true);
    };

    const QString body = text.mid(1);
    const int sp = body.indexOf(' ');
    const QString cmd = (sp < 0 ? body : body.left(sp)).toLower();
    const QString rest = sp < 0 ? QString() : body.mid(sp + 1);

    if (cmd == "nick") {
        const QString nn = rest.trimmed();
        if (nn.isEmpty()) { sys("Upotreba: /nick <novi_nadimak>"); return true; }
        const QString old = m_s.nickname();
        m_s.setNickname(nn);
        m_s.sync();
        m_network->setNickname(nn);
        m_board->setNickname(nn);
        applyWindowTitle();
        m_userList->updateSelf(nn);
        sys(QStringLiteral("Nadimak promenjen: %1 → %2").arg(old, nn));
        return true;
    }
    if (cmd == "ping") {
        if (const Peer *p = findPeerByName(rest)) { const QString id = p->clientId, nick = p->nickname; m_network->sendPing(id); sys(QStringLiteral("Ping poslat ka %1…").arg(nick)); }
        else sys(QStringLiteral("Korisnik „%1” nije pronađen.").arg(rest.trimmed()));
        return true;
    }
    if (cmd == "msg" || cmd == "w" || cmd == "whisper") {
        const int s2 = rest.indexOf(' ');
        const QString who = s2 < 0 ? rest : rest.left(s2);
        const QString msg = s2 < 0 ? QString() : rest.mid(s2 + 1);
        if (s2 < 0 || msg.trimmed().isEmpty()) { sys("Upotreba: /msg <nadimak> <poruka>"); return true; }
        if (const Peer *p = findPeerByName(who)) {
            const QString id = p->clientId, nick = p->nickname;
            getOrCreatePrivateRoom(id, nick);
            onPrivateMessageSubmitted(id, msg);
        } else {
            sys(QStringLiteral("Korisnik „%1” nije pronađen.").arg(who));
        }
        return true;
    }
    if (cmd == "whois") {
        if (const Peer *p = findPeerByName(rest)) showUserInfo(p->clientId);
        else sys(QStringLiteral("Korisnik „%1” nije pronađen.").arg(rest.trimmed()));
        return true;
    }
    if (cmd == "buzz") {
        if (const Peer *p = findPeerByName(rest)) { const QString id = p->clientId, nick = p->nickname; sendBuzz(id); sys(QStringLiteral("Buzz poslat ka %1.").arg(nick)); }
        else sys(QStringLiteral("Korisnik „%1” nije pronađen.").arg(rest.trimmed()));
        return true;
    }
    if (cmd == "call") {
        if (const Peer *p = findPeerByName(rest)) startCall(QString(p->clientId));
        else sys(QStringLiteral("Korisnik „%1” nije pronađen.").arg(rest.trimmed()));
        return true;
    }
    if (cmd == "join") {
        const QString name = rest.trimmed();
        if (name.isEmpty()) sys("Upotreba: /join <naziv_kanala>");
        else m_tabs->setCurrentWidget(getOrCreateChannel(name));
        return true;
    }
    if (cmd == "clear") {
        if (room) room->clearConversation();
        if (!channel.isEmpty()) m_history->clearChannel(channel);
        else if (!targetId.isEmpty()) m_history->clearPrivate(targetId);
        return true;
    }
    if (cmd == "help") {
        sys("Komande: /nick <ime>, /ping <korisnik>, /msg <korisnik> <tekst>, /whois <korisnik>, "
            "/me <akcija>, /buzz <korisnik>, /call <korisnik>, /join <kanal>, /clear, /help");
        return true;
    }
    sys(QStringLiteral("Nepoznata komanda: /%1. Ukucaj /help za listu komandi.").arg(cmd));
    return true;
}

// ======================================================================= users
void MainWindow::openPrivateChat(const QString &clientId) { getOrCreatePrivateRoom(clientId, displayNameFor(clientId)); }

void MainWindow::createNewChannel() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Novi kanal", "Naziv kanala:", QLineEdit::Normal, QString(), &ok);
    if (ok && !name.trimmed().isEmpty()) getOrCreateChannel(name.trimmed());
}

void MainWindow::openGlobalSearch() {
    GlobalSearchDialog dlg(m_history.get(), this);
    connect(&dlg, &GlobalSearchDialog::resultActivated, this, &MainWindow::onGlobalSearchResult);
    dlg.exec();
}

void MainWindow::onGlobalSearchResult(const QString &scope, const QString &roomKey, const QString &text) {
    ChatRoomWidget *room = nullptr;
    if (scope == "channel") room = m_tabs->getChannel(roomKey) ? m_tabs->getChannel(roomKey) : getOrCreateChannel(roomKey);
    else room = getOrCreatePrivateRoom(roomKey, m_um->getPeer(roomKey) ? displayNameFor(roomKey)
                                                                       : m_history->privateDisplayName(roomKey));
    if (!room) return;
    m_tabs->setCurrentWidget(room);
    if (!text.isEmpty()) room->openFindBarWith(text);
}

void MainWindow::toggleIgnoreUser(const QString &clientId) {
    const QString name = displayNameFor(clientId);
    if (m_ignored.contains(clientId)) {
        m_ignored.remove(clientId);
        statusBar()->showMessage(QStringLiteral("Ignorisanje ukinuto za %1.").arg(name), 4000);
    } else {
        m_ignored.insert(clientId);
        statusBar()->showMessage(QStringLiteral("Korisnik %1 je ignorisan.").arg(name), 4000);
    }
    m_userList->refreshPeer(clientId);
}

void MainWindow::toggleBlockUser(const QString &clientId) {
    const QString name = displayNameFor(clientId);
    if (m_blocked.contains(clientId)) {
        unblockUser(clientId);
        return;
    }
    m_blocked.insert(clientId);
    m_network->discardPendingFor(clientId);
    auto blocked = m_s.blockedUsers();
    blocked[clientId] = name;
    m_s.setBlockedUsers(blocked);
    m_s.sync();
    statusBar()->showMessage(QStringLiteral("Korisnik %1 je blokiran.").arg(name), 4000);
    m_userList->refreshPeer(clientId);
}

void MainWindow::unblockUser(const QString &clientId) {
    auto blocked = m_s.blockedUsers();
    const Peer *p = m_um->getPeer(clientId);
    const QString name = p ? p->nickname : blocked.value(clientId, clientId);
    m_blocked.remove(clientId);
    if (blocked.contains(clientId)) {
        blocked.remove(clientId);
        m_s.setBlockedUsers(blocked);
        m_s.sync();
    }
    statusBar()->showMessage(QStringLiteral("Blokada ukinuta za %1.").arg(name), 4000);
    m_userList->refreshPeer(clientId);
}

void MainWindow::showUserInfo(const QString &clientId) {
    const Peer *p = m_um->getPeer(clientId);
    if (!p) return;
    QVariantMap info{{"nickname", p->nickname}, {"hostname", p->hostname}, {"logon_name", p->logonName},
                     {"ip", p->ip}, {"port", p->tcpPort}, {"status", p->status},
                     {"latency_ms", p->latencyMs}, {"window_active", p->windowActive}, {"os_info", p->osInfo},
                     {"cpu_info", p->cpuInfo}, {"ram_mb", p->ramMb}, {"avatar_b64", p->avatarB64},
                     {"ignored", m_ignored.contains(clientId)}, {"blocked", m_blocked.contains(clientId)},
                     {"is_self", false}, {"verified", m_known->isVerified(clientId)},
                     {"verify_code", verificationCode(m_identity.id(), clientId)}};
    UserInfoDialog dlg(p->nickname, info, this);
    connect(&dlg, &UserInfoDialog::verifiedChanged, this, [this, clientId](bool on) {
        m_known->setVerified(clientId, on);
        m_userList->refreshPeer(clientId);
    });
    dlg.exec();
}

void MainWindow::showOwnInfo() {
    const QStringList ips = sysinfo::localIps();
    QVariantMap info{{"nickname", m_s.nickname()}, {"hostname", sysinfo::hostName()}, {"logon_name", sysinfo::logonName()},
                     {"ip", ips.isEmpty() ? QStringLiteral("—") : ips.join(", ")},
                     {"port", m_network->listenPort() > 0 ? QVariant(m_network->listenPort()) : QVariant(QStringLiteral("—"))},
                     {"status", m_currentStatus}, {"latency_ms", QVariant()}, {"window_active", isActiveWindow()},
                     {"os_info", sysinfo::osInfo()}, {"cpu_info", sysinfo::cpuInfo()}, {"ram_mb", sysinfo::ramMb()},
                     {"avatar_b64", loadAvatarB64()}, {"app_version", APP_VERSION}, {"is_self", true}};
    UserInfoDialog dlg(QStringLiteral("%1 (Ti)").arg(m_s.nickname()), info, this);
    dlg.exec();
}

void MainWindow::refreshUserDiscovery() {
    m_network->refresh();
    statusBar()->showMessage("Tražim korisnike u mreži…", 3000);
}

void MainWindow::onStatusChanged(int index) {
    const QString status = m_statusCombo->itemData(index).toString();
    m_currentStatus = status;
    m_network->broadcastStatus(status);
    m_userList->updateSelf(std::nullopt, status);
    updateTrayIcon();
}

void MainWindow::pingUser(const QString &clientId) { m_network->sendPing(clientId); }

void MainWindow::onPongReceived(const QString &clientId, int latencyMs) {
    statusBar()->showMessage(QStringLiteral("Ping ka %1: %2 ms").arg(displayNameFor(clientId)).arg(latencyMs), 4000);
}

void MainWindow::sendBuzz(const QString &clientId) {
    if (m_blocked.contains(clientId)) {
        statusBar()->showMessage("Ne možeš slati buzz blokiranom korisniku.", 4000);
        return;
    }
    m_network->sendBuzz(clientId);
    m_sound.playBuzz();
}

void MainWindow::onBuzzReceived(const QString &senderId) {
    if (m_ignored.contains(senderId) || m_blocked.contains(senderId)) return;
    if (nowSecs() - m_lastBuzz.value(senderId) < BUZZ_COOLDOWN_S) return;
    m_lastBuzz.insert(senderId, nowSecs());
    const QString name = displayNameFor(senderId);
    m_sound.playBuzz();
    statusBar()->showMessage(QStringLiteral("🔔 Buzz od %1!").arg(name), 4000);
    notifyMessage(senderId, "Buzz!", QStringLiteral("%1 ti šalje buzz.").arg(name));
}

void MainWindow::onUserJoined(const QString &clientId) {
    m_tabs->mainRoom()->appendMessage("Sistem", QStringLiteral("%1 se pridružio mreži.").arg(displayNameFor(clientId)), false, true);
    checkNickname(clientId);
    m_plugins->dispatchUserJoined(clientId);
    m_network->syncBoardTo(clientId, m_board->posts());
}

// Isti nadimak na drugom uređaju: nov telefon ili pokušaj lažnog predstavljanja.
void MainWindow::checkNickname(const QString &clientId) {
    const Peer *p = m_um->getPeer(clientId);
    if (!p || !m_known->remember(clientId, p->nickname)) return;
    const QString text = QStringLiteral("Nadimak „%1” već koristi drugi uređaj. Pre poverljivog razgovora uporedi kod: "
                                        "desni klik na korisnika → podaci o korisniku → Provera osobe.").arg(p->nickname);
    m_tabs->mainRoom()->appendMessage("Sistem", text, false, true);
    showNotification("Proveri korisnika", text);
}

void MainWindow::onUserLeft(const QString &clientId) { m_plugins->dispatchUserLeft(clientId); }

// ======================================================================= auto away
void MainWindow::setupAutoAway() {
    m_lastActivity = nowSecs();
    qApp->installEventFilter(this);
    m_idleTimer = new QTimer(this);
    m_idleTimer->setInterval(30000);
    connect(m_idleTimer, &QTimer::timeout, this, &MainWindow::checkIdle);
    m_idleTimer->start();
}

bool MainWindow::eventFilter(QObject *obj, QEvent *ev) {
    switch (ev->type()) {
    case QEvent::KeyPress: case QEvent::MouseButtonPress: case QEvent::MouseMove: case QEvent::Wheel:
        m_lastActivity = nowSecs();
        if (m_autoAwayActive) restoreFromAutoAway();
        break;
    default: break;
    }
    return QMainWindow::eventFilter(obj, ev);
}

void MainWindow::checkIdle() {
    if (!m_s.autoAwayEnabled() || m_autoAwayActive) return;
    if (m_currentStatus != STATUS_ONLINE) return;
    if (nowSecs() - m_lastActivity >= m_s.autoAwayMinutes() * 60.0) {
        m_statusBeforeAway = m_currentStatus;
        m_autoAwayActive = true;
        const int i = m_statusCombo->findData(STATUS_AWAY);
        if (i >= 0) m_statusCombo->setCurrentIndex(i);
    }
}

void MainWindow::restoreFromAutoAway() {
    if (!m_statusBeforeAway.isEmpty()) {
        const int i = m_statusCombo->findData(m_statusBeforeAway);
        if (i >= 0) m_statusCombo->setCurrentIndex(i);
    }
    m_autoAwayActive = false;
    m_statusBeforeAway.clear();
}

// ======================================================================= file transfer
QString MainWindow::zipFolderForSend(const QString &folder) {
    auto *dir = new QTemporaryDir(QDir::tempPath() + "/lanwave_XXXXXX");
    dir->setAutoRemove(false);
    if (!dir->isValid()) {
        delete dir;
        QMessageBox::warning(this, "Greška", "Nije uspelo pakovanje foldera:\nNe mogu da napravim privremeni folder.");
        return QString();
    }
    QString base = QFileInfo(folder).fileName();
    if (base.isEmpty()) base = "folder";
    const QString zipPath = dir->path() + "/" + base + ".zip";
    delete dir;
    QString err;
    if (!zipFolder(folder, zipPath, &err)) {
        QMessageBox::warning(this, "Greška", QStringLiteral("Nije uspelo pakovanje foldera:\n%1").arg(err));
        QDir(QFileInfo(zipPath).absolutePath()).removeRecursively();
        return QString();
    }
    m_ephemeral.insert(zipPath);
    return zipPath;
}

void MainWindow::cleanupEphemeral(const QString &path) {
    if (!m_ephemeral.contains(path)) return;
    m_ephemeral.remove(path);
    QFile::remove(path);
    const QFileInfo parent(QFileInfo(path).absolutePath());
    if (parent.fileName().startsWith("lanwave_") && QDir(parent.absoluteFilePath()).isEmpty())
        QDir().rmdir(parent.absoluteFilePath());
}

void MainWindow::cleanupStaleVoiceTempDirs(int maxAgeDays) {
    const QDir tmp(QDir::tempPath());
    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-maxAgeDays);
    for (const QFileInfo &fi : tmp.entryInfoList({"lanwave_voice_*"}, QDir::Dirs | QDir::NoDotAndDotDot))
        if (fi.lastModified() < cutoff) QDir(fi.absoluteFilePath()).removeRecursively();
}

QString MainWindow::chooseRecipient() {
    QStringList names, ids;
    for (const auto &peer : m_um->allPeers()) {
        if (m_blocked.contains(peer.clientId) || peer.status == STATUS_OFFLINE) continue;
        names << QStringLiteral("%1 (%2) · %3").arg(peer.nickname, peer.ip, peer.clientId.left(8));
        ids << peer.clientId;
    }
    if (names.isEmpty()) {
        statusBar()->showMessage("Nema dostupnih primalaca.", 5000);
        return {};
    }
    bool ok = false;
    const auto choice = QInputDialog::getItem(this, "Pošalji fajl", "Izaberi primaoca:", names, 0, false, &ok);
    return ok ? ids.value(names.indexOf(choice)) : QString();
}

void MainWindow::onFileSendRequested(const QString &target) {
    const bool direct = m_um->getPeer(target) || m_tabs->getPrivateChat(target);
    const QString targetId = direct ? target : chooseRecipient();
    if (targetId.isEmpty()) return;
    if (imageRecipients(targetId, true).isEmpty()) {
        statusBar()->showMessage("Primalac nije dostupan ili je blokiran.", 5000);
        return;
    }
    QString path = QFileDialog::getOpenFileName(this, "Izaberi fajl za slanje");
    if (path.isEmpty()) {
        const QString folder = QFileDialog::getExistingDirectory(this, "Ili izaberi folder za slanje");
        if (folder.isEmpty()) return;
        path = zipFolderForSend(folder);
        if (path.isEmpty()) return;
    }
    offerFile(targetId, path);
}

void MainWindow::offerFile(const QString &targetId, const QString &path) {
    if (imageRecipients(targetId, true).isEmpty() || !QFileInfo(path).isFile()) {
        cleanupEphemeral(path);
        statusBar()->showMessage("Primalac ili fajl više nije dostupan.", 5000);
        return;
    }
    const QString tid = newUuid();
    m_pendingSends.insert(tid, {path, targetId, false});
    m_network->sendFileOffer(targetId, QJsonObject{{"transfer_id", tid},
                                                   {"filename", QFileInfo(path).fileName()},
                                                   {"size", double(QFileInfo(path).size())}});
    statusBar()->showMessage(QStringLiteral("Ponuda za fajl '%1' poslata.").arg(QFileInfo(path).fileName()), 4000);
}

QStringList MainWindow::imageRecipients(const QString &target, bool direct) const {
    QStringList ids;
    for (const auto &peer : m_um->allPeers()) {
        if (direct && peer.clientId != target) continue;
        if (peer.status != STATUS_OFFLINE && peer.canReceiveFiles && !m_blocked.contains(peer.clientId)) ids << peer.clientId;
    }
    return ids;
}

void MainWindow::sendAttachments(const QString &target, bool direct, const QStringList &paths, const QImage &image) {
    const auto recipients = imageRecipients(target, direct);
    if (recipients.isEmpty()) {
        statusBar()->showMessage("Nema dostupnih primalaca.", 5000);
        return;
    }
    QStringList pictures, files;
    for (const auto &path : paths) {
        const QFileInfo file(path);
        if (!file.isReadable() || (!file.isDir() && !file.isFile())) {
            statusBar()->showMessage("Prilog nije dostupan: " + file.fileName(), 5000);
            return;
        }
        if (file.isFile() && file.size() <= MAX_AUTO_ACCEPT_IMAGE_BYTES && !imageExtension(path).isEmpty())
            pictures << path;
        else files << path;
    }
    if (pictures.isEmpty() && files.isEmpty() && image.isNull()) return;
    const QString fileTarget = direct ? target : files.isEmpty() ? QString() : chooseRecipient();
    if (!files.isEmpty() && fileTarget.isEmpty()) return;

    QStringList summary;
    const int imageCount = pictures.size() + (image.isNull() ? 0 : 1);
    if (imageCount) {
        const auto to = direct ? displayNameFor(target)
                               : QStringLiteral("#%1 (svi dostupni korisnici: %2)").arg(target).arg(recipients.size());
        summary << QStringLiteral("Slike (%1) → %2").arg(imageCount).arg(to);
    }
    if (!files.isEmpty())
        summary << QStringLiteral("Fajlovi i folderi (%1) → %2").arg(files.size()).arg(displayNameFor(fileTarget));
    QMessageBox confirm(QMessageBox::Question, "Pošalji priloge", summary.join('\n'),
                        QMessageBox::Ok | QMessageBox::Cancel, this);
    confirm.setTextFormat(Qt::PlainText);
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.button(QMessageBox::Ok)->setText(bc::tr("chat.send_button"));
    if (!image.isNull()) {
        confirm.setIconPixmap(QPixmap::fromImage(image.scaled(240, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    } else {
        QStringList names;
        for (const auto &path : paths) names << QFileInfo(path).fileName();
        confirm.setInformativeText(names.mid(0, 4).join("\n") + (names.size() > 4 ? "\n…" : ""));
    }
    if (confirm.exec() != QMessageBox::Ok) return;
    if (!image.isNull()) {
        QString dir;
        if (m_s.saveChatHistory()) {
            dir = QDir::homePath() + "/.lanwave/sent_images";
        } else {
            if (!m_clipboardDir) m_clipboardDir = std::make_unique<QTemporaryDir>();
            dir = m_clipboardDir->path();
        }
        const auto path = QDir(dir).filePath("Slika-" + newUuid() + ".png");
        if (dir.isEmpty() || !QDir().mkpath(dir) || !image.save(path, "PNG")) {
            statusBar()->showMessage("Ne mogu da sačuvam sliku iz klipborda.", 5000);
            return;
        }
        if (QFileInfo(path).size() > MAX_AUTO_ACCEPT_IMAGE_BYTES) {
            QFile::remove(path);
            statusBar()->showMessage("Slika iz klipborda je veća od 20 MB.", 6000);
            return;
        }
        pictures << path;
    }
    for (const auto &path : pictures) offerImage(target, direct, path, recipients);
    for (const auto &path : files) {
        const auto prepared = QFileInfo(path).isDir() ? zipFolderForSend(path) : path;
        if (!prepared.isEmpty()) offerFile(fileTarget, prepared);
    }
}

void MainWindow::onImageSendRequested(const QString &target) {
    const bool isPrivate = m_um->getPeer(target) || m_tabs->getPrivateChat(target);
    const QString path = QFileDialog::getOpenFileName(this, "Izaberi sliku za slanje", QString(),
                                                      "Slike (*.png *.jpg *.jpeg *.bmp *.gif *.webp)");
    if (path.isEmpty()) return;
    offerImage(target, isPrivate, path, imageRecipients(target, isPrivate));
}

void MainWindow::offerImage(const QString &target, bool isPrivate, const QString &path, const QStringList &recipients) {
    const auto available = imageRecipients(target, isPrivate);
    QStringList confirmed;
    for (const auto &id : recipients)
        if (available.contains(id)) confirmed << id;
    if (confirmed.isEmpty()) {
        statusBar()->showMessage("Nema dostupnih primalaca.", 5000);
        return;
    }
    if (QFileInfo(path).size() > MAX_AUTO_ACCEPT_IMAGE_BYTES) {
        statusBar()->showMessage("Slika je veća od 20 MB. Pošalji je kao fajl.", 6000);
        return;
    }
    if (imageExtension(path).isEmpty() || QPixmap(path).isNull()) {
        QMessageBox::warning(this, "Greška", "Izabrani fajl nije validna slika.");
        return;
    }
    const QString channelKey = isPrivate ? QString() : target;
    auto *room = isPrivate ? getOrCreatePrivateRoom(target, displayNameFor(target), false)
                           : m_tabs->getChannel(target);
    const QString messageId = newMessageId();
    const QString filename = QFileInfo(path).fileName();
    const double size = double(QFileInfo(path).size());
    for (const QString &rid : std::as_const(confirmed)) {
        const QString tid = newUuid();
        m_pendingSends.insert(tid, {path, rid, true});
        m_network->sendFileOffer(rid, QJsonObject{{"transfer_id", tid}, {"filename", filename}, {"size", size},
                                                  {"is_image", true}, {"message_id", messageId},
                                                  {"channel", channelKey.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(channelKey)}});
    }
    if (room) room->appendImageMessage(m_s.nickname(), path, filename, true, QDateTime(), messageId, m_identity.id());
    if (!channelKey.isEmpty()) persistEntry("channel", channelKey, channelKey, messageId, m_identity.id(), m_s.nickname(), filename, true, "image", path);
    else persistEntry("private", target, displayNameFor(target), messageId, m_identity.id(), m_s.nickname(), filename, true, "image", path);
    statusBar()->showMessage(QStringLiteral("Ponuda za sliku '%1' poslata.").arg(filename), 4000);
}

void MainWindow::onVoiceMessageReady(const QString &target, const QString &recorded, int durationMs) {
    QString path = recorded;
    if (m_s.saveChatHistory()) {   // privremeni folder se briše, a istorija treba da ostane
        const QDir dir(QDir::homePath() + "/.lanwave/sent_voice");
        const QString kept = dir.filePath(newUuid() + ".wav");
        if (dir.mkpath(".") && QFile::rename(recorded, kept)) path = kept;
    }
    const bool isPrivate = m_um->getPeer(target) || m_tabs->getPrivateChat(target);
    if (isPrivate && m_blocked.contains(target)) {
        statusBar()->showMessage("Ne možeš slati glasovne poruke blokiranom korisniku.", 4000);
        return;
    }
    QStringList recipients;
    QString channelKey;
    ChatRoomWidget *room = nullptr;
    if (isPrivate) {
        recipients << target;
        room = getOrCreatePrivateRoom(target, displayNameFor(target), false);
    } else {
        for (const Peer &p : m_um->allPeers())
            if (p.canReceiveFiles && !m_blocked.contains(p.clientId)) recipients << p.clientId;
        channelKey = target;
        room = m_tabs->getChannel(target);
    }
    const QString messageId = newMessageId();
    const QString filename = QFileInfo(path).fileName();
    const double size = QFileInfo(path).isFile() ? double(QFileInfo(path).size()) : 0.0;
    for (const QString &rid : std::as_const(recipients)) {
        const QString tid = newUuid();
        m_pendingSends.insert(tid, {path, rid, true});
        m_network->sendFileOffer(rid, QJsonObject{{"transfer_id", tid}, {"filename", filename}, {"size", size},
                                                  {"is_voice", true}, {"duration_ms", durationMs}, {"message_id", messageId},
                                                  {"channel", channelKey.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(channelKey)}});
    }
    if (room) room->appendVoiceMessage(m_s.nickname(), path, durationMs, true, QDateTime(), messageId, m_identity.id());
    const QJsonObject extra{{"duration_ms", durationMs}};
    if (!channelKey.isEmpty()) persistEntry("channel", channelKey, channelKey, messageId, m_identity.id(), m_s.nickname(), "", true, "voice", path, extra);
    else persistEntry("private", target, displayNameFor(target), messageId, m_identity.id(), m_s.nickname(), "", true, "voice", path, extra);
    statusBar()->showMessage("Glasovna poruka poslata.", 4000);
}

void MainWindow::onFileOfferReceived(const QString &senderId, const QJsonObject &info) {
    const QString tid = info.value("transfer_id").toString();
    const bool isImage = info.value("is_image").toBool();
    const bool isVoice = info.value("is_voice").toBool();
    const qint64 declared = qint64(info.value("size").toDouble(-1));
    if (tid.isEmpty() || declared < 0 || m_pendingOffers.contains(tid)) return;

    if (m_blocked.contains(senderId) || m_ignored.contains(senderId)) {
        m_network->respondFileOffer(senderId, tid, false);
        return;
    }

    if (isImage || isVoice) {
        const qint64 limit = isImage ? MAX_AUTO_ACCEPT_IMAGE_BYTES : MAX_AUTO_ACCEPT_VOICE_BYTES;
        if (declared > limit) {
            m_network->respondFileOffer(senderId, tid, false);
            statusBar()->showMessage(
                QStringLiteral("Odbijeno: %1 od %2 prelazi limit od %3 MB za automatsko prihvatanje.")
                    .arg(isImage ? "slika" : "glasovna poruka", displayNameFor(senderId))
                    .arg(limit / (1024 * 1024)), 6000);
            return;
        }
        PendingOffer o;
        o.senderId = senderId;
        o.filename = info.value("filename").toString();
        o.isImage = isImage;
        o.isVoice = isVoice;
        o.durationMs = info.value("duration_ms").toInt();
        o.messageId = info.value("message_id").toString();
        o.channel = info.value("channel").isNull() ? QString() : info.value("channel").toString();
        m_pendingOffers.insert(tid, o);
        m_recv->expect(tid, senderId, declared, isImage ? FileReceiver::Kind::Image : FileReceiver::Kind::Voice);
        m_network->respondFileOffer(senderId, tid, true);
        m_plugins->dispatchFileOffer(senderId, info);
        return;
    }

    int fromSender = 0;
    for (const auto &q : std::as_const(m_offerQueue)) {
        if (q.second.value("transfer_id").toString() == tid) return;
        fromSender += q.first == senderId;
    }
    if (fromSender >= MAX_WAITING_OFFERS) {
        m_network->respondFileOffer(senderId, tid, false);
        return;
    }
    m_offerQueue.append({senderId, info});
    showNextOffer();
}

// Ponude se prikazuju jedna po jedna i ne blokiraju ostatak programa.
void MainWindow::showNextOffer() {
    if (m_offerBox || m_offerQueue.isEmpty()) return;
    const auto [sender, info] = m_offerQueue.first();
    m_offerBox = new QMessageBox(QMessageBox::Question, "Ponuda fajla",
        QStringLiteral("%1 ti nudi fajl: %2 (%3 KB)\nPrihvatiti?")
            .arg(displayNameFor(sender), info.value("filename").toString(),
                 QString::number(info.value("size").toDouble() / 1024.0, 'f', 1)),
        QMessageBox::Yes | QMessageBox::No, this);
    m_offerBox->setTextFormat(Qt::PlainText);   // nadimak i ime fajla su tuđi tekst
    auto *rejectAll = m_offerBox->addButton("Odbij sve", QMessageBox::DestructiveRole);
    m_offerBox->setDefaultButton(QMessageBox::No);
    m_offerBox->setModal(false);
    m_offerBox->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_offerBox, &QMessageBox::finished, this, [this, box = m_offerBox, rejectAll] {
        const bool accepted = box->clickedButton() == box->button(QMessageBox::Yes);
        const bool all = box->clickedButton() == rejectAll;
        m_offerBox = nullptr;
        do {
            const auto [from, offer] = m_offerQueue.takeFirst();
            answerFileOffer(from, offer, accepted);
        } while (all && !m_offerQueue.isEmpty());
        QTimer::singleShot(0, this, &MainWindow::showNextOffer);
    });
    m_offerBox->show();
}

void MainWindow::answerFileOffer(const QString &senderId, const QJsonObject &info, bool accepted) {
    const QString tid = info.value("transfer_id").toString();
    accepted = accepted && !m_blocked.contains(senderId);
    if (accepted) {
        PendingOffer o;
        o.senderId = senderId;
        o.filename = info.value("filename").toString();
        m_pendingOffers.insert(tid, o);
        m_recv->expect(tid, senderId, qint64(info.value("size").toDouble(-1)));
    }
    m_network->respondFileOffer(senderId, tid, accepted);
    m_plugins->dispatchFileOffer(senderId, info);
}

void MainWindow::onFileResponseReceived(const QString &senderId, const QString &tid, bool accepted) {
    if (!m_pendingSends.contains(tid) || m_pendingSends.value(tid).targetId != senderId) return;
    const PendingSend ps = m_pendingSends.take(tid);
    if (!accepted) {
        if (!ps.isImage) statusBar()->showMessage("Primalac je odbio fajl.", 4000);
        cleanupEphemeral(ps.path);
        return;
    }
    auto *task = new FileSendTask(tid, ps.path, m_network->openFileStream(senderId), this);
    m_activeSends.insert(tid, task);

    const QString path = ps.path;
    if (ps.isImage) {
        connect(task, &FileSendTask::finished, this, [this, task](const QString &id) {
            m_activeSends.remove(id);
            task->deleteLater();
        });
        connect(task, &FileSendTask::error, this, [this, task](const QString &id, const QString &) {
            m_activeSends.remove(id);
            task->deleteLater();
        });
        task->start();
        return;
    }

    auto *dlg = new QProgressDialog(QStringLiteral("Šaljem %1…").arg(QFileInfo(path).fileName()), "Otkaži", 0, 100, this);
    dlg->setWindowTitle("Transfer fajla");
    dlg->setMinimumDuration(0);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    connect(dlg, &QProgressDialog::canceled, task, &FileSendTask::cancel);
    connect(task, &FileSendTask::progress, dlg, [dlg](const QString &, qint64 sent, qint64 total) {
        if (total > 0) dlg->setValue(int(double(sent) / double(total) * 100));
    });
    connect(task, &FileSendTask::finished, this, [this, dlg, task, path](const QString &id) {
        dlg->setValue(100);
        dlg->close();
        statusBar()->showMessage("Transfer završen.", 4000);
        m_activeSends.remove(id);
        cleanupEphemeral(path);
        task->deleteLater();
    });
    connect(task, &FileSendTask::error, this, [this, dlg, task, path](const QString &id, const QString &msg) {
        dlg->close();
        statusBar()->showMessage(QStringLiteral("Greška transfera: %1").arg(msg), 5000);
        m_activeSends.remove(id);
        cleanupEphemeral(path);
        task->deleteLater();
    });
    connect(task, &FileSendTask::canceled, this, [this, dlg, task, path](const QString &id) {
        dlg->close();
        m_activeSends.remove(id);
        cleanupEphemeral(path);
        task->deleteLater();
    });
    task->start();
}

void MainWindow::onFileTransferStarted(const QString &tid, const QString &filename, qint64) {
    auto it = m_pendingOffers.constFind(tid);
    if (it != m_pendingOffers.constEnd() && (it->isImage || it->isVoice)) return;
    statusBar()->showMessage(QStringLiteral("Primam fajl: %1…").arg(filename));
}

void MainWindow::onFileTransferProgress(const QString &tid, qint64 received, qint64 total) {
    auto it = m_pendingOffers.constFind(tid);
    if (it != m_pendingOffers.constEnd() && (it->isImage || it->isVoice)) return;
    if (total > 0) statusBar()->showMessage(QStringLiteral("Primam fajl… %1%").arg(int(double(received) / double(total) * 100)));
}

void MainWindow::onFileTransferFinished(const QString &tid, const QString &savedPath) {
    const bool had = m_pendingOffers.contains(tid);
    const PendingOffer o = m_pendingOffers.take(tid);
    if (had && (o.isImage || o.isVoice)) {
        const QString display = displayNameFor(o.senderId);
        if (m_blocked.contains(o.senderId) || m_ignored.contains(o.senderId)) return;
        ChatRoomWidget *room = !o.channel.isEmpty() ? getOrCreateChannel(o.channel)
                                                    : getOrCreatePrivateRoom(o.senderId, display, false);
        if (room && (room->hasMessage(o.messageId) || m_history->contains(scopeOf(o.channel), o.channel.isEmpty() ? o.senderId : o.channel, o.messageId))) return;
        if (o.isImage) {
            const QString filename = o.filename.isEmpty() ? QFileInfo(savedPath).fileName() : o.filename;
            if (room) {
                room->appendImageMessage(display, savedPath, filename, false, QDateTime(), o.messageId, o.senderId);
                if (m_s.showUnreadBadges()) maybeMarkUnread(room);
                if (!isFocusedOnRoom(room)) m_sound.playMessage();
                notifyMessage(o.senderId, QStringLiteral("%1 je poslao/la sliku").arg(display), filename);
            }
            if (!o.channel.isEmpty()) persistEntry("channel", o.channel, o.channel, o.messageId, o.senderId, display, filename, false, "image", savedPath);
            else persistEntry("private", o.senderId, display, o.messageId, o.senderId, display, filename, false, "image", savedPath);
        } else {
            if (room) {
                room->appendVoiceMessage(display, savedPath, o.durationMs, false, QDateTime(), o.messageId, o.senderId);
                if (m_s.showUnreadBadges()) maybeMarkUnread(room);
                if (!isFocusedOnRoom(room)) m_sound.playMessage();
                notifyMessage(o.senderId, QStringLiteral("%1 je poslao/la glasovnu poruku").arg(display), formatDurationMs(o.durationMs));
            }
            const QJsonObject extra{{"duration_ms", o.durationMs}};
            if (!o.channel.isEmpty()) persistEntry("channel", o.channel, o.channel, o.messageId, o.senderId, display, "", false, "voice", savedPath, extra);
            else persistEntry("private", o.senderId, display, o.messageId, o.senderId, display, "", false, "voice", savedPath, extra);
        }
        if (room && !o.messageId.isEmpty()) {
            m_network->sendReceipt(o.senderId, o.channel, o.messageId, false);
            if (m_s.readReceipts()) room->trackRead(o.messageId);
        }
        return;
    }
    statusBar()->showMessage(QStringLiteral("Fajl sačuvan: %1").arg(savedPath), 6000);
    showNotification("Transfer završen", QStringLiteral("Fajl sačuvan u %1").arg(savedPath));
}

// ======================================================================= host session / settings / theme
void MainWindow::toggleHostSession() {
    if (!m_dedicated) {
        bool ok = false;
        const int port = QInputDialog::getInt(this, "Host Session", "Port servera:", m_s.serverPort(), 1024, 65535, 1, &ok);
        if (!ok) return;
        m_dedicated = new ChatServer(port, ChatServer::defaultDataDir(), this);
        connect(m_dedicated, &ChatServer::logMessage, this, [this](const QString &m) { statusBar()->showMessage(m, 4000); });
        if (m_dedicated->start()) {
            m_hostAction->setText(bc::tr("menu.host_session_stop"));
            const QStringList ips = sysinfo::localIps();
            const QString link = m_dedicated->createInvite(ips.isEmpty() ? QStringLiteral("127.0.0.1") : ips.first()).toLink();
            QMessageBox box(QMessageBox::Information, "Host Session",
                QStringLiteral("Server je pokrenut na portu %1.\n\nPošalji ovu pozivnicu samo ljudima koje želiš na serveru. Oni je unose u "
                               "Podešavanja → Mreža:\n\n%2\n\nRanija pozivnica više ne važi; već primljeni uređaji ostaju.").arg(port).arg(link),
                QMessageBox::Ok, this);
            box.setTextFormat(Qt::PlainText);
            box.setTextInteractionFlags(Qt::TextSelectableByMouse);
            auto *copy = box.addButton("Kopiraj pozivnicu", QMessageBox::ActionRole);
            box.exec();
            if (box.clickedButton() == copy) QApplication::clipboard()->setText(link);
        } else {
            m_dedicated->deleteLater();
            m_dedicated = nullptr;
        }
    } else {
        m_dedicated->stop();
        m_dedicated->deleteLater();
        m_dedicated = nullptr;
        m_hostAction->setText(bc::tr("menu.host_session_start"));
    }
}

void MainWindow::openSettings() {
    SettingsHost host;
    host.hotkeyActive = [this] { return m_hotkey->isActive(); };
    host.hotkeyError = [this] { return m_hotkey->lastError(); };
    host.playTestSound = [this](double) { m_sound.playMessage(); };
    host.clearHistory = [this] { clearAllChatHistory(); };
    host.unblockUser = [this](const QString &id) { unblockUser(id); };
    SettingsDialog dlg(m_s, m_themes, host, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const bool oldServer = m_s.useCentralServer();
    const QString oldHost = m_s.serverHost();
    const int oldPort = m_s.serverPort();
    const QString oldKey = m_s.serverId() + m_s.serverInvite();
    const QString oldLang = m_s.language(), oldIface = m_s.networkInterfaceIp();
    dlg.applyToSettings();
    loadTheme();
    applyWindowTitle();
    const QString av = loadAvatarB64();
    m_userList->updateSelf(m_s.nickname(), std::nullopt, av);
    m_board->setNickname(m_s.nickname());
    m_network->shareSystemInfo = m_s.shareSystemInfo();
    m_network->setAvatar(av);
    if (m_network->nickname != m_s.nickname()) m_network->setNickname(m_s.nickname());
    applyGlobalHotkey();
    const bool addressChanged = m_s.useCentralServer() && (oldHost != m_s.serverHost() || oldPort != m_s.serverPort()
                                                               || oldKey != m_s.serverId() + m_s.serverInvite());
    if (oldServer != m_s.useCentralServer() || addressChanged || oldLang != m_s.language() || oldIface != m_s.networkInterfaceIp())
        QMessageBox::information(this, bc::tr("common.restart_title"), bc::tr("common.restart_note"));
}

void MainWindow::changeTheme(const QString &name) {
    m_s.setTheme(name);
    m_s.sync();
    loadTheme();
}

void MainWindow::loadTheme() { m_themes.applyTheme(m_s.theme()); }

// ======================================================================= export
void MainWindow::exportBoard(const QString &fmt) {
    const QString ext = fmt == "txt" ? "txt" : "html";
    const QString path = QFileDialog::getSaveFileName(this, "Izvezi istoriju", QStringLiteral("oglasna_tabla.%1").arg(ext),
                                                      QStringLiteral("*.%1").arg(ext));
    if (path.isEmpty()) return;
    if (m_board->exportHistory(path, fmt)) statusBar()->showMessage(QStringLiteral("Istorija izvezena u %1").arg(path), 4000);
}

static QString exportTimestamp(const QString &raw) {
    const QDateTime dt = QDateTime::fromString(raw, Qt::ISODate);
    return dt.isValid() ? dt.toString("yyyy-MM-dd HH:mm:ss") : raw;
}

QString MainWindow::renderChatExportTxt(const QString &label, const QJsonArray &entries) const {
    QStringList lines{QStringLiteral("Istorija razgovora: %1").arg(label), QString(40, '='), QString()};
    for (const auto &v : entries) {
        const QJsonObject e = v.toObject();
        const QString ts = exportTimestamp(e.value("timestamp").toString());
        const QString author = e.value("author").toString("?");
        const QString kind = e.value("kind").toString("message");
        if (e.value("deleted").toBool()) lines << QStringLiteral("[%1] %2: [obrisana poruka]").arg(ts, author);
        else if (kind == "action") lines << QStringLiteral("[%1] * %2 %3").arg(ts, author, e.value("text").toString());
        else if (kind == "image") lines << QStringLiteral("[%1] %2: 🖼️ [slika: %3]").arg(ts, author, e.value("text").toString());
        else if (kind == "voice") lines << QStringLiteral("[%1] %2: 🎤 [glasovna poruka]").arg(ts, author);
        else lines << QStringLiteral("[%1] %2: %3").arg(ts, author, e.value("text").toString());
    }
    if (entries.isEmpty()) lines << "(nema sačuvanih poruka)";
    return lines.join('\n') + "\n";
}

QString MainWindow::renderChatExportHtml(const QString &label, const QJsonArray &entries) const {
    QStringList rows;
    for (const auto &v : entries) {
        const QJsonObject e = v.toObject();
        const QString ts = htmlEscape(exportTimestamp(e.value("timestamp").toString()));
        const QString author = htmlEscape(e.value("author").toString("?"));
        const QString kind = e.value("kind").toString("message");
        const QString nameColor = e.value("is_self").toBool() ? "#3f6fb0" : "#c0392b";
        if (e.value("deleted").toBool()) {
            rows << QStringLiteral("<div style=\"padding:3px 0; color:#8a95a5;\">[%1] <b>%2:</b> <i>[obrisana poruka]</i></div>").arg(ts, author);
        } else if (kind == "action") {
            rows << QStringLiteral("<div style=\"color:#8a6d3b; font-style:italic; padding:3px 0;\"><span style=\"color:#8a95a5;\">[%1]</span> * %2 %3</div>")
                        .arg(ts, author, processLine(e.value("text").toString()));
        } else if (kind == "image") {
            rows << QStringLiteral("<div style=\"padding:3px 0;\"><span style=\"color:#8a95a5;\">[%1]</span> <b style=\"color:%2;\">%3:</b> <i style=\"color:#8a95a5;\">🖼️ [slika: %4]</i></div>")
                        .arg(ts, nameColor, author, htmlEscape(e.value("text").toString()));
        } else if (kind == "voice") {
            rows << QStringLiteral("<div style=\"padding:3px 0;\"><span style=\"color:#8a95a5;\">[%1]</span> <b style=\"color:%2;\">%3:</b> <i style=\"color:#8a95a5;\">🎤 [glasovna poruka]</i></div>")
                        .arg(ts, nameColor, author);
        } else {
            rows << QStringLiteral("<div style=\"padding:3px 0;\"><span style=\"color:#8a95a5;\">[%1]</span> <b style=\"color:%2;\">%3:</b> %4</div>")
                        .arg(ts, nameColor, author, renderBodyWithQuotes(e.value("text").toString()));
        }
    }
    const QString body = rows.isEmpty() ? QStringLiteral("<p style=\"color:#8a95a5;\">(nema sačuvanih poruka)</p>") : rows.join('\n');
    const QString safe = htmlEscape(label);
    return QStringLiteral("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>%1 — LanWave</title></head>"
                          "<body style=\"font-family: 'Segoe UI', Arial, sans-serif; background:#f4f6f8; color:#1c1f24; max-width:820px; margin:24px auto; padding:0 16px;\">"
                          "<h2>%1</h2>%2<hr><p style=\"color:#8a95a5; font-size:12px;\">Izvezeno iz LanWave.</p></body></html>")
        .arg(safe, body);
}

bool MainWindow::exportCurrentChatTo(const QString &path, const QString &fmt) {
    QString scope, key, label;
    if (!m_tabs->currentRoomInfo(&scope, &key, &label)) return false;
    const QJsonArray entries = scope == "channel" ? m_history->channelMessages(key, ChatHistoryManager::ALL)
                                                 : m_history->privateMessages(key, ChatHistoryManager::ALL);
    const QString content = fmt == "html" ? renderChatExportHtml(label, entries) : renderChatExportTxt(label, entries);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        statusBar()->showMessage(QStringLiteral("Izvoz nije uspeo: %1").arg(f.errorString()), 5000);
        return false;
    }
    f.write(content.toUtf8());
    statusBar()->showMessage(QStringLiteral("Razgovor izvezen u %1").arg(path), 4000);
    return true;
}

void MainWindow::exportCurrentChat(const QString &fmt) {
    QString scope, key, label;
    if (!m_tabs->currentRoomInfo(&scope, &key, &label)) {
        statusBar()->showMessage("Nema otvorenog razgovora za izvoz.", 4000);
        return;
    }
    QString safe = label;
    safe.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
    safe = safe.trimmed();
    if (safe.isEmpty()) safe = "razgovor";
    const QString ext = fmt == "txt" ? "txt" : "html";
    const QString path = QFileDialog::getSaveFileName(this, "Izvezi razgovor", QStringLiteral("%1.%2").arg(safe, ext),
                                                      QStringLiteral("*.%1").arg(ext));
    if (!path.isEmpty()) exportCurrentChatTo(path, fmt);
}

// ======================================================================= plugins / about
void MainWindow::showPluginsInfo() {
    if (m_plugins->plugins().isEmpty()) {
        QMessageBox::information(this, "Plugini", "Nema učitanih plugina.");
        return;
    }
    QStringList lines;
    for (IPlugin *p : m_plugins->plugins())
        lines << QStringLiteral("• %1 v%2 — %3").arg(p->name(), p->version(), p->description());
    QMessageBox::information(this, "Učitani plugini", lines.join('\n'));
}

void MainWindow::reloadPlugins() {
    m_plugins->unloadAll();
    const QStringList errors = m_plugins->discoverAndLoad();
    QString msg = QStringLiteral("Učitano %1 plugin(a).").arg(m_plugins->plugins().size());
    if (!errors.isEmpty()) msg += "\n\nGreške:\n" + errors.join('\n');
    QMessageBox::information(this, "Plugini", msg);
}

void MainWindow::showAbout() {
    QMessageBox::about(this, QStringLiteral("%1 — %2").arg(bc::tr("menu.about"), APP_NAME),
                       QStringLiteral("<h3>%1 %2</h3><p>%3</p>").arg(APP_NAME, APP_VERSION, bc::tr("settings.about_description")));
}

// ======================================================================= events
void MainWindow::changeEvent(QEvent *ev) {
    if (ev->type() == QEvent::WindowStateChange && m_titleBar) {
        m_titleBar->refreshMaximizeIcon();
    } else if (ev->type() == QEvent::ActivationChange && m_network && m_userList) {
        const bool active = isActiveWindow();
        if (active && m_tabs) {
            m_tabs->markCurrentRead();
            if (auto *room = qobject_cast<ChatRoomWidget *>(m_tabs->currentWidget()))
                room->historyView()->viewport()->update();
        }
        m_network->broadcastFocus(active);
        m_userList->updateSelf(std::nullopt, std::nullopt, std::nullopt, active);
    }
    QMainWindow::changeEvent(ev);
}

void MainWindow::closeEvent(QCloseEvent *ev) {
    if (m_network->pendingCount() &&
        QMessageBox::question(this, "Poruke na čekanju",
                              "Neke poruke još čekaju vezu. Zatvori LanWave i odbaci ih?",
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        ev->ignore();
        return;
    }
    m_calls->hangUp();
    m_plugins->unloadAll();
    m_network->stop();
    if (m_dedicated) m_dedicated->stop();
    m_hotkey->stop();
    QMainWindow::closeEvent(ev);
}

} // namespace bc
