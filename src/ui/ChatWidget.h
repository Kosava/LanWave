// Tabovani prikaz: Main Channel, kanali i privatni razgovori.
#pragma once
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QPushButton>
#include <QSet>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QToolButton>
#include <QWidget>
#include <memory>
#include <utility>

namespace bc {

class VoiceRecorder;

struct MessageEntry {
    QString kind = QStringLiteral("message");   // message | action | image | voice
    QString author;
    QString text;
    bool isSelf = false;
    QDateTime timestamp;
    QList<std::pair<QString, QSet<QString>>> reactions;   // redosled ubacivanja
    QString senderId;
    QSet<QString> deliveredTo, readBy;
    bool edited = false;
    bool deleted = false;
    bool pinned = false;
    int blockNumber = -1;
    // image
    bool imageAvailable = false;
    QString resourceName;
    // voice
    QString audioPath;
    int durationMs = 0;
    bool audioAvailable = false;
};

class ChatRoomWidget : public QWidget {
    Q_OBJECT
public:
    static constexpr double TYPING_THROTTLE_SECONDS = 2.5;
    static constexpr int TYPING_INDICATOR_TIMEOUT_MS = 4000;
    static constexpr int REPLY_SNIPPET_MAX = 80;
    static constexpr int IMAGE_THUMB_MAX = 220;

    explicit ChatRoomWidget(const QString &title, bool isPrivate = false, QWidget *parent = nullptr);
    ~ChatRoomWidget() override;

    QString title;
    bool isPrivate;
    QString myClientId;
    void applyReceipt(const QString &sender, const QString &id, bool read);
    void trackRead(const QString &id);
    void restoreState(const QString &id, const QJsonObject &entry);   // izmene i oznake iz istorije
    QJsonArray reactionsToJson(const QString &id) const;
    void clearConversation();
    void openGallery(const QString &id = {});
    QStringList galleryIds() const;

    QString appendMessage(const QString &author, const QString &text, bool isSelf = false, bool isSystem = false,
                          const QDateTime &timestamp = QDateTime(), const QString &messageId = QString(),
                          const QString &senderId = QString());
    QString appendAction(const QString &author, const QString &actionText, const QDateTime &timestamp = QDateTime(),
                         const QString &messageId = QString(), const QString &senderId = QString());
    QString appendImageMessage(const QString &author, const QString &imagePath, const QString &filename = QString(),
                               bool isSelf = false, const QDateTime &timestamp = QDateTime(),
                               const QString &messageId = QString(), const QString &senderId = QString());
    QString appendVoiceMessage(const QString &author, const QString &audioPath, int durationMs = 0,
                               bool isSelf = false, const QDateTime &timestamp = QDateTime(),
                               const QString &messageId = QString(), const QString &senderId = QString());

    QString buildMessageHtml(const QString &messageId) const;
    // Vraća aktivan emoji reaktora ili "" ako je skinut (toggle off)
    QString toggleReaction(const QString &messageId, const QString &emoji, const QString &reactorId);
    bool editMessage(const QString &messageId, const QString &newText, const QString &editorId);
    bool deleteMessage(const QString &messageId, const QString &deleterId);
    void togglePin(const QString &messageId, bool pinned);
    bool scrollToMessage(const QString &messageId);
    void showTypingIndicator(const QString &nickname);
    void openFindBarWith(const QString &text);
    void setVoiceRecordingUi(bool recording, int elapsedSeconds = 0);
    void setVoiceButtonEnabled(bool enabled);

    bool hasMessage(const QString &id) const { return !id.isEmpty() && m_registry.contains(id); }
    const QHash<QString, MessageEntry> &registry() const { return m_registry; }
    const QStringList &pinnedIds() const { return m_pinnedIds; }
    QTextBrowser *historyView() const { return m_history; }
    QTextEdit *inputEdit() const { return m_input; }
    QString typingText() const { return m_typingLabel->text(); }
    bool findBarVisible() const { return !m_findBar->isHidden(); }
    int findMatchCount() const { return int(m_findMatches.size()); }
    bool pinBannerVisible() const { return !m_pinBanner->isHidden(); }
    QToolButton *voiceButton() const { return m_voiceBtn; }
    QToolButton *voiceCancelButton() const { return m_voiceCancelBtn; }
    QWidget *replyBar() const { return m_replyBar; }
    QToolButton *boldButton() const { return m_boldBtn; }
    QToolButton *italicButton() const { return m_italicBtn; }
    void submitForTest() { submit(); }
    void activateLinkForTest(const QUrl &url) { onAnchorClicked(url); }
    QString currentVoiceId() const { return m_currentVoiceId; }
    void startReplyForTest(const QString &id) { startReply(id); }

signals:
    void messageVisible(const QString &sender, const QString &id);
    void messageSubmitted(const QString &text);
    void attachmentsRequested(const QStringList &paths, const QImage &image);
    void fileSendRequested();
    void imageSendRequested();
    void voiceToggleRequested();
    void voiceCancelRequested();
    void clearRequested();
    void reactionRequested(const QString &messageId, const QString &emoji);
    void editRequested(const QString &messageId, const QString &newText);
    void deleteRequested(const QString &messageId);
    void pinRequested(const QString &messageId, bool pinned);
    void typingRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void registerSmileyResources();
    void ensureVoicePlayer();
    QWidget *buildFindBar();
    void toggleFindBar();
    void closeFindBar();
    void onFindTextChanged(const QString &text);
    void recomputeMatches(const QString &text);
    void gotoMatch(int idx);
    void findNext();
    void findPrevious();

    void updateCommandPopup();
    void showCommandPopup(const QList<std::pair<QString, QString>> &matches);
    void applyCommandPopupItem(QListWidgetItem *item);

    void showEmojiMenu();
    void insertEmoji(const QString &emoji, QMenu *menu);
    void startReply(const QString &messageId);
    void cancelReply();
    void submit();
    void maybeEmitTyping();
    void clearTypingIndicator();

    void renderMessageBlock(const QString &messageId, bool isNew);
    QString reactionsHtml(const MessageEntry &e) const;
    void refreshPinBanner();
    void startEditMessage(const QString &messageId);
    void startDeleteMessage(const QString &messageId);
    void showHistoryContextMenu(const QPoint &pos);
    void insertQuote(const QString &rawText);
    void onAnchorClicked(const QUrl &url);

    void toggleVoicePlayback(const QString &messageId);
    void onVoiceStateChanged(QMediaPlayer::PlaybackState state);
    void onVoiceTick();

    void checkVisibleMessages();
    QSet<QString> m_awaitingRead;
    QTimer m_readTimer;
    QHash<QString, MessageEntry> m_registry;
    QHash<int, QString> m_blockToMessageId;
    QHash<QString, QString> m_imageFullPaths;
    QString m_currentVoiceId;
    qint64 m_voicePositionMs = 0;
    QStringList m_pinnedIds;
    double m_lastTypingSent = 0;
    QString m_replyTargetId;

    QWidget *m_pinBanner;
    QVBoxLayout *m_pinBannerLayout;
    QTextBrowser *m_history;
    QMediaPlayer *m_voicePlayer = nullptr;
    QAudioOutput *m_voiceOut = nullptr;
    QTimer *m_voiceTimer;
    QLabel *m_typingLabel;
    QTimer *m_typingHideTimer;

    QWidget *m_findBar = nullptr;
    QLineEdit *m_findInput = nullptr;
    QLabel *m_findCount = nullptr;
    QList<QTextCursor> m_findMatches;
    int m_findIdx = -1;

    QToolButton *m_boldBtn, *m_italicBtn, *m_emojiBtn, *m_fileBtn, *m_imageBtn, *m_voiceBtn, *m_voiceCancelBtn,
        *m_clearBtn, *m_findBtn;
    QWidget *m_replyBar;
    QLabel *m_replyLabel;
    QTextEdit *m_input;
    QPushButton *m_sendBtn;
    QListWidget *m_cmdPopup;
};

class ChatTabWidget : public QTabWidget {
    Q_OBJECT
public:
    explicit ChatTabWidget(const QString &mainChannelName, const QString &myClientId = QString(),
                           QWidget *parent = nullptr);

    ChatRoomWidget *mainRoom() const { return m_mainRoom; }
    ChatRoomWidget *addChannel(const QString &name, bool closable = true);
    ChatRoomWidget *openPrivateChat(const QString &clientId, const QString &displayName, bool switchTo = true);
    ChatRoomWidget *getOrCreatePrivateChat(const QString &clientId, const QString &displayName, bool switchTo = true);
    ChatRoomWidget *getChannel(const QString &name) const { return m_rooms.value(name, nullptr); }
    ChatRoomWidget *getPrivateChat(const QString &clientId) const { return m_privateTabs.value(clientId, nullptr); }
    bool currentRoomInfo(QString *scope, QString *key, QString *label) const;
    QStringList channelNames() const { return m_rooms.keys(); }
    QStringList privateIds() const { return m_privateTabs.keys(); }

    void markUnread(ChatRoomWidget *room, bool mentioned = false);
    void markCurrentRead() { onCurrentChanged(currentIndex()); }
    QString baseTitle(QWidget *w) const { return m_baseTitles.value(w); }
    VoiceRecorder *voiceRecorder() const { return m_recorder; }

signals:
    void messageVisible(const QString &sender, const QString &channel, const QString &id);
    void messageSubmitted(const QString &channel, const QString &text);
    void privateMessageSubmitted(const QString &clientId, const QString &text);
    void attachmentsRequested(const QString &target, bool isPrivate, const QStringList &paths, const QImage &image);
    void fileSendRequested(const QString &target);
    void imageSendRequested(const QString &target);
    void voiceMessageReady(const QString &target, const QString &path, int durationMs);
    void voiceRecordingFailed(const QString &message);
    void channelClearRequested(const QString &name);
    void privateClearRequested(const QString &clientId);
    void channelReactionRequested(const QString &channel, const QString &messageId, const QString &emoji);
    void privateReactionRequested(const QString &clientId, const QString &messageId, const QString &emoji);
    void channelEditRequested(const QString &channel, const QString &messageId, const QString &text);
    void privateEditRequested(const QString &clientId, const QString &messageId, const QString &text);
    void channelDeleteRequested(const QString &channel, const QString &messageId);
    void privateDeleteRequested(const QString &clientId, const QString &messageId);
    void channelPinRequested(const QString &channel, const QString &messageId, bool pinned);
    void privatePinRequested(const QString &clientId, const QString &messageId, bool pinned);
    void channelTypingRequested(const QString &channel);
    void privateTypingRequested(const QString &clientId);

private:
    void wireCommon(ChatRoomWidget *room, const QString &target);
    void onVoiceToggle(ChatRoomWidget *room, const QString &target);
    void onVoiceCancel();
    void onRecorderStarted();
    void onRecorderTick(int seconds);
    void onRecorderStopped(const QString &path, int durationMs);
    void onRecorderError(const QString &message);
    void setOtherVoiceButtonsEnabled(ChatRoomWidget *except, bool enabled);
    void refreshTabLabel(QWidget *room);
    void onCurrentChanged(int index);
    void onTabCloseRequested(int index);

    QString m_mainName, m_myId;
    ChatRoomWidget *m_mainRoom = nullptr;
    QHash<QString, ChatRoomWidget *> m_rooms;
    QHash<QString, ChatRoomWidget *> m_privateTabs;
    QHash<QWidget *, QString> m_baseTitles;
    QHash<QWidget *, QString> m_unread;     // "unread" | "mention"
    VoiceRecorder *m_recorder;
    ChatRoomWidget *m_recRoom = nullptr;
    QString m_recTarget;
};

} // namespace bc
