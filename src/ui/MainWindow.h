// Glavni prozor: spaja mrežni sloj, plugine i UI komponente.
#pragma once
#include "CallWindow.h"
#include "ChatWidget.h"
#include "CustomTitleBar.h"
#include "MessageBoardWidget.h"
#include "SoundManager.h"
#include "ThemeManager.h"
#include "UserListWidget.h"
#include "../config/Settings.h"
#include "../core/ChatHistory.h"
#include "../core/ChatServer.h"
#include "../core/FileTransfer.h"
#include "../core/GlobalHotkey.h"
#include "../core/INetwork.h"
#include "../core/UserManager.h"
#include "../plugins/PluginManager.h"

#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include "../core/Identity.h"
#include "../core/KnownPeers.h"

#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>
#include <QSet>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QTemporaryDir>
#include <memory>

namespace bc {

class MainWindow : public QMainWindow, public IAppContext {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // --- IAppContext (API za plugine) ---
    void sendChatMessage(const QString &channel, const QString &text) override { onChannelMessageSubmitted(channel, text); }
    void sendPrivateMessage(const QString &clientId, const QString &text) override { onPrivateMessageSubmitted(clientId, text); }
    void showNotification(const QString &title, const QString &text) override;
    QString currentStatus() const override { return m_currentStatus; }
    QString displayNameFor(const QString &clientId) const override;

    // --- pristup za testove / main ---
    INetwork *network() const { return m_network; }
    UserManager *userManager() const { return m_um.get(); }
    ChatTabWidget *chatTabs() const { return m_tabs; }
    UserListWidget *userList() const { return m_userList; }
    MessageBoardWidget *messageBoard() const { return m_board; }
    ChatHistoryManager *chatHistory() const { return m_history.get(); }
    PluginManager *pluginManager() const { return m_plugins.get(); }
    GlobalHotkey *globalHotkey() const { return m_hotkey; }
    FileReceiver *fileReceiveServer() const { return m_recv; }
    QComboBox *statusCombo() const { return m_statusCombo; }
    CustomTitleBar *titleBar() const { return m_titleBar; }
    QSystemTrayIcon *trayIcon() const { return m_tray; }
    int waitingOffers() const { return int(m_offerQueue.size()); }
    QMessageBox *offerBox() const { return m_offerBox; }
    bool isIgnored(const QString &id) const { return m_ignored.contains(id); }
    bool isBlocked(const QString &id) const { return m_blocked.contains(id); }
    CallManager *calls() const { return m_calls; }
    CallWindow *callWindow() const { return m_callWindow; }
    ChatServer *dedicatedServer() const { return m_dedicated; }

    // Javne radnje (koriste ih meniji, komande i testovi)
    bool tryHandleCommand(const QString &text, const QString &channel = QString(), const QString &targetId = QString());
    void onChannelMessageSubmitted(const QString &channel, const QString &text);
    void onPrivateMessageSubmitted(const QString &targetId, const QString &text);
    void startCall(const QString &clientId);
    void toggleIgnoreUser(const QString &clientId);
    void toggleBlockUser(const QString &clientId);
    void unblockUser(const QString &clientId);
    void clearAllChatHistory();
    ChatRoomWidget *getOrCreateChannel(const QString &name);
    ChatRoomWidget *getOrCreatePrivateRoom(const QString &clientId, const QString &displayName, bool switchTo = true);
    QString renderChatExportTxt(const QString &label, const QJsonArray &entries) const;
    QString renderChatExportHtml(const QString &label, const QJsonArray &entries) const;
    bool exportCurrentChatTo(const QString &path, const QString &fmt);
    void openSearchResult(const QString &scope, const QString &roomKey, const QString &text) { onGlobalSearchResult(scope, roomKey, text); }
    void toggleWindowVisibility();
    void showAndRaise();
    void applyGlobalHotkey();
    void checkIdle();                       // javno radi testova
    void markActivityForTest(double secsAgo) { m_lastActivity = QDateTime::currentSecsSinceEpoch() - secsAgo; }
    bool autoAwayActive() const { return m_autoAwayActive; }
    QString lastStatusMessage() const { return statusBar()->currentMessage(); }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void changeEvent(QEvent *ev) override;
    void closeEvent(QCloseEvent *ev) override;

private:
    struct PendingSend { QString path; QString targetId; bool isImage = false; };
    struct PendingOffer {
        QString senderId, filename, messageId, channel;
        bool isImage = false, isVoice = false;
        int durationMs = 0;
    };

    INetwork *createNetworkBackend();
    QString loadAvatarB64() const;
    void buildUi();
    void buildMenu();
    void buildToolbar();
    void setupTray();
    void updateTrayIcon();
    void wireNetworkSignals();
    void setupCalls();
    void setupAutoAway();
    void restoreFromAutoAway();
    void applyWindowTitle();

    // poruke
    void onChatMessageReceived(const QString &channel, const QString &senderId, const QString &text, const QString &messageId);
    void onPrivateMessageReceived(const QString &senderId, const QString &text, const QString &messageId);
    bool textMentionsMe(const QString &text) const;
    bool textMentionsEveryone(const QString &text) const;
    bool isFocusedOnRoom(ChatRoomWidget *room) const;
    void maybeMarkUnread(ChatRoomWidget *room, bool mentioned = false);
    void notifyMessage(const QString &senderId, const QString &title, const QString &text, bool force = false);
    ChatRoomWidget *roomFor(const QString &channel, const QString &senderId) const;

    // istorija
    void replayChannelHistory(ChatRoomWidget *room, const QString &name);
    void replayPrivateHistory(ChatRoomWidget *room, const QString &clientId);
    void renderHistoryEntry(ChatRoomWidget *room, const QJsonObject &entry);
    void persistEntry(const QString &scope, const QString &key, const QString &displayName, const QString &id,
                      const QString &senderId, const QString &author, const QString &text, bool isSelf,
                      const QString &kind = QStringLiteral("message"), const QString &path = QString(),
                      const QJsonObject &extra = {});
    void persistEdit(const QString &scope, const QString &key, const QString &id, const QString &sender, const QString &text);
    void persistDelete(const QString &scope, const QString &key, const QString &id, const QString &sender);
    void persistMarks(ChatRoomWidget *room, const QString &scope, const QString &key, const QString &id);
    bool alreadyReceived(ChatRoomWidget *room, const QString &scope, const QString &key, const QString &id,
                         const QString &sender, const QString &channel);
    void showNextOffer();
    void answerFileOffer(const QString &senderId, const QJsonObject &info, bool accepted);

    // reakcije/pin/edit/delete/typing
    void onReactionReceived(const QString &senderId, const QString &channel, const QString &messageId, const QString &emoji);
    void onPinReceived(const QString &senderId, const QString &channel, const QString &messageId, bool pinned);
    void onEditReceived(const QString &senderId, const QString &channel, const QString &messageId, const QString &text);
    void onDeleteReceived(const QString &senderId, const QString &channel, const QString &messageId);
    void onTypingReceived(const QString &senderId, const QString &channel);

    // korisnici
    void openPrivateChat(const QString &clientId);
    void showUserInfo(const QString &clientId);
    void showOwnInfo();
    void refreshUserDiscovery();
    void onStatusChanged(int index);
    void pingUser(const QString &clientId);
    void sendBuzz(const QString &clientId);
    void onPongReceived(const QString &clientId, int latencyMs);
    void onBuzzReceived(const QString &senderId);
    void onUserJoined(const QString &clientId);
    void checkNickname(const QString &clientId);
    void onUserLeft(const QString &clientId);
    const Peer *findPeerByName(const QString &name) const;

    // fajlovi/slike/glas
    void sendAttachments(const QString &target, bool isPrivate, const QStringList &paths, const QImage &image);
    void offerFile(const QString &targetId, const QString &path);
    QString chooseRecipient();
    void offerImage(const QString &target, bool isPrivate, const QString &path, const QStringList &recipients);
    QStringList imageRecipients(const QString &target, bool isPrivate) const;
    std::unique_ptr<QTemporaryDir> m_clipboardDir;
    void onFileSendRequested(const QString &targetOrChannel);
    void onImageSendRequested(const QString &targetOrChannel);
    void onVoiceMessageReady(const QString &targetOrChannel, const QString &path, int durationMs);
    void onFileOfferReceived(const QString &senderId, const QJsonObject &info);
    void onFileResponseReceived(const QString &senderId, const QString &transferId, bool accepted);
    void onFileTransferStarted(const QString &transferId, const QString &filename, qint64 size);
    void onFileTransferProgress(const QString &transferId, qint64 received, qint64 total);
    void onFileTransferFinished(const QString &transferId, const QString &savedPath);
    QString zipFolderForSend(const QString &folder);
    void cleanupEphemeral(const QString &path);
    void cleanupStaleVoiceTempDirs(int maxAgeDays = 7);

    // meni akcije
    void createNewChannel();
    void openGlobalSearch();
    void onGlobalSearchResult(const QString &scope, const QString &roomKey, const QString &text);
    void toggleHostSession();
    void openSettings();
    void changeTheme(const QString &name);
    void loadTheme();
    void exportBoard(const QString &fmt);
    void exportCurrentChat(const QString &fmt);
    void showPluginsInfo();
    void reloadPlugins();
    void showAbout();

    Settings &m_s;
    ThemeManager m_themes;
    QString m_currentStatus;
    Identity m_identity;
    std::unique_ptr<KnownPeers> m_known;
    std::unique_ptr<UserManager> m_um;
    INetwork *m_network = nullptr;
    ChatServer *m_dedicated = nullptr;
    FileReceiver *m_recv = nullptr;
    QHash<QString, FileSendTask *> m_activeSends;
    QHash<QString, PendingOffer> m_pendingOffers;
    QList<QPair<QString, QJsonObject>> m_offerQueue;   // ponude fajlova koje čekaju odgovor
    QMessageBox *m_offerBox = nullptr;
    QHash<QString, double> m_lastBuzz;
    QHash<QString, PendingSend> m_pendingSends;
    QSet<QString> m_ephemeral;
    QSet<QString> m_ignored, m_blocked;
    std::unique_ptr<ChatHistoryManager> m_history;
    std::unique_ptr<PluginManager> m_plugins;
    SoundManager m_sound;
    CallManager *m_calls = nullptr;
    CallWindow *m_callWindow = nullptr;

    ChatTabWidget *m_tabs = nullptr;
    UserListWidget *m_userList = nullptr;
    MessageBoardWidget *m_board = nullptr;
    CustomTitleBar *m_titleBar = nullptr;
    QComboBox *m_statusCombo = nullptr;
    QAction *m_hostAction = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    QAction *m_trayToggle = nullptr;
    QHash<QString, QAction *> m_trayStatus;
    QActionGroup *m_trayGroup = nullptr;
    GlobalHotkey *m_hotkey = nullptr;

    double m_lastActivity = 0;
    bool m_autoAwayActive = false;
    QString m_statusBeforeAway;
    QTimer *m_idleTimer = nullptr;
};

} // namespace bc
