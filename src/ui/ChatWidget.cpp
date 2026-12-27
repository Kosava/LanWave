#include "ChatWidget.h"
#include "ImageViewerDialog.h"
#include "Smileys.h"
#include "TextFormat.h"
#include "../core/I18n.h"
#include "../core/VoiceRecorder.h"

#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QIcon>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QRegularExpression>
#include <QShortcut>
#include <QSizePolicy>
#include <QTextBlock>
#include <QTextDocument>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace bc {

using namespace textfmt;

static double nowSecs() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

static QString newMessageIdLocal() { return QUuid::createUuid().toString(QUuid::Id128); }

// ID poruke stiže sa mreže i ulazi u HTML, pa se neobičan zamenjuje lokalnim.
static QString usableId(const QString &id) {
    static const QRegularExpression ok(QStringLiteral("\\A[A-Za-z0-9_-]{1,64}\\z"));
    return ok.match(id).hasMatch() ? id : newMessageIdLocal();
}

static QString snippetFor(const MessageEntry &e) {
    if (!e.text.isEmpty()) return e.text;
    if (e.kind == "image") return QStringLiteral("🖼️ slika");
    if (e.kind == "voice") return QStringLiteral("🎤 glasovna poruka");
    return QString();
}

// ===================================================================== ChatRoomWidget
ChatRoomWidget::ChatRoomWidget(const QString &title_, bool isPrivate_, QWidget *parent)
    : QWidget(parent), title(title_), isPrivate(isPrivate_) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 10, 14, 14);
    layout->setSpacing(4);

    m_pinBanner = new QWidget;
    m_pinBanner->setObjectName("pinBanner");
    m_pinBannerLayout = new QVBoxLayout(m_pinBanner);
    m_pinBannerLayout->setContentsMargins(4, 2, 4, 2);
    m_pinBannerLayout->setSpacing(2);
    m_pinBanner->setVisible(false);
    layout->addWidget(m_pinBanner);

    m_history = new QTextBrowser;
    m_history->setObjectName("chatHistory");
    auto *emptyLayout = new QVBoxLayout(m_history->viewport());
    auto *empty = new QLabel(bc::tr("chat.empty"));
    empty->setObjectName("emptyChat");
    empty->setAlignment(Qt::AlignCenter);
    empty->setAttribute(Qt::WA_TransparentForMouseEvents);
    emptyLayout->addWidget(empty);
    connect(m_history->document(), &QTextDocument::contentsChanged, empty, [this, empty] {
        empty->setVisible(m_history->document()->isEmpty());
    });
    m_readTimer.setSingleShot(true);
    connect(&m_readTimer, &QTimer::timeout, this, &ChatRoomWidget::checkVisibleMessages);
    m_history->viewport()->installEventFilter(this);
    m_history->installEventFilter(this);
    m_history->setOpenLinks(false);
    connect(m_history, &QTextBrowser::anchorClicked, this, &ChatRoomWidget::onAnchorClicked);
    m_history->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_history, &QWidget::customContextMenuRequested, this, &ChatRoomWidget::showHistoryContextMenu);
    layout->addWidget(m_history, 1);
    registerSmileyResources();

    m_voiceTimer = new QTimer(this);
    m_voiceTimer->setInterval(500);
    connect(m_voiceTimer, &QTimer::timeout, this, &ChatRoomWidget::onVoiceTick);

    m_typingLabel = new QLabel;
    m_typingLabel->setTextFormat(Qt::PlainText);
    m_typingLabel->setStyleSheet("color: #8a95a5; font-style: italic; font-size: 11px; padding: 1px 4px;");
    layout->addWidget(m_typingLabel);
    m_typingHideTimer = new QTimer(this);
    m_typingHideTimer->setSingleShot(true);
    m_typingHideTimer->setInterval(TYPING_INDICATOR_TIMEOUT_MS);
    connect(m_typingHideTimer, &QTimer::timeout, this, [this] { m_typingLabel->clear(); });

    m_findBar = buildFindBar();
    m_findBar->setVisible(false);
    layout->addWidget(m_findBar);

    auto *findShortcut = new QShortcut(QKeySequence("Ctrl+F"), this);
    findShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(findShortcut, &QShortcut::activated, this, &ChatRoomWidget::toggleFindBar);

    auto *composer = new QFrame;
    composer->setObjectName("composer");
    auto *composeLayout = new QVBoxLayout(composer);
    composeLayout->setContentsMargins(10, 6, 10, 8);
    composeLayout->setSpacing(2);
    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(4);
    m_boldBtn = new QToolButton;
    m_boldBtn->setText("B");
    m_boldBtn->setCheckable(true);
    QFont f = m_boldBtn->font();
    f.setBold(true);
    m_boldBtn->setFont(f);

    m_italicBtn = new QToolButton;
    m_italicBtn->setText("I");
    m_italicBtn->setCheckable(true);
    QFont f2 = m_italicBtn->font();
    f2.setItalic(true);
    m_italicBtn->setFont(f2);

    m_emojiBtn = new QToolButton;
    m_emojiBtn->setText("😀");
    m_emojiBtn->setIcon(QIcon(":/icons/smile.svg"));
    connect(m_emojiBtn, &QToolButton::clicked, this, &ChatRoomWidget::showEmojiMenu);

    m_fileBtn = new QToolButton;
    m_fileBtn->setText("📎");
    m_fileBtn->setIcon(QIcon(":/icons/attach.svg"));
    m_fileBtn->setToolTip(bc::tr("chat.send_file_tooltip"));
    connect(m_fileBtn, &QToolButton::clicked, this, &ChatRoomWidget::fileSendRequested);

    m_imageBtn = new QToolButton;
    m_imageBtn->setText("🖼️");
    m_imageBtn->setIcon(QIcon(":/icons/image.svg"));
    m_imageBtn->setToolTip(bc::tr("chat.send_image_tooltip"));
    connect(m_imageBtn, &QToolButton::clicked, this, &ChatRoomWidget::imageSendRequested);

    m_voiceBtn = new QToolButton;
    m_voiceBtn->setText("🎤");
    m_voiceBtn->setIcon(QIcon(":/icons/mic.svg"));
    m_voiceBtn->setToolTip(bc::tr("chat.send_voice_tooltip"));
    connect(m_voiceBtn, &QToolButton::clicked, this, &ChatRoomWidget::voiceToggleRequested);

    m_voiceCancelBtn = new QToolButton;
    m_voiceCancelBtn->setText("✖");
    m_voiceCancelBtn->setToolTip(bc::tr("chat.cancel_voice_tooltip"));
    m_voiceCancelBtn->setVisible(false);
    connect(m_voiceCancelBtn, &QToolButton::clicked, this, &ChatRoomWidget::voiceCancelRequested);

    m_clearBtn = new QToolButton;
    m_clearBtn->setText("🧹");
    m_clearBtn->setIcon(QIcon(":/icons/clear.svg"));
    m_clearBtn->setToolTip(bc::tr("chat.clear_tooltip"));
    connect(m_clearBtn, &QToolButton::clicked, this, [this] {
        clearConversation();
        emit clearRequested();
    });

    m_findBtn = new QToolButton;
    m_findBtn->setText("🔍");
    m_findBtn->setIcon(QIcon(":/icons/find.svg"));
    m_findBtn->setToolTip(bc::tr("chat.find_tooltip"));
    connect(m_findBtn, &QToolButton::clicked, this, &ChatRoomWidget::toggleFindBar);

    m_emojiBtn->setObjectName("emojiPicker");
    m_emojiBtn->setToolTip("Emoji");
    m_boldBtn->setObjectName("formatBold");
    m_italicBtn->setObjectName("formatItalic");
    for (auto *button : {m_emojiBtn, m_fileBtn, m_imageBtn, m_voiceBtn, m_voiceCancelBtn,
                         m_boldBtn, m_italicBtn, m_findBtn, m_clearBtn}) {
        button->setCursor(Qt::PointingHandCursor);
        button->setIconSize(QSize(19, 19));
    }
    for (auto *button : {m_emojiBtn, m_fileBtn, m_imageBtn, m_voiceBtn, m_voiceCancelBtn})
        toolbar->addWidget(button);
    toolbar->addSpacing(10);
    toolbar->addWidget(m_boldBtn);
    toolbar->addWidget(m_italicBtn);
    toolbar->addSpacing(10);
    toolbar->addWidget(m_findBtn);
    toolbar->addWidget(m_clearBtn);
    toolbar->addStretch();

    m_replyBar = new QWidget;
    m_replyBar->setObjectName("replyBar");
    auto *replyRow = new QHBoxLayout(m_replyBar);
    replyRow->setContentsMargins(4, 2, 4, 2);
    replyRow->setSpacing(4);
    m_replyLabel = new QLabel;
    m_replyLabel->setTextFormat(Qt::PlainText);
    m_replyLabel->setStyleSheet("font-style:italic;");
    auto *replyCancel = new QToolButton;
    replyCancel->setText("✕");
    replyCancel->setToolTip(bc::tr("chat.cancel_reply_tooltip"));
    connect(replyCancel, &QToolButton::clicked, this, &ChatRoomWidget::cancelReply);
    replyRow->addWidget(m_replyLabel, 1);
    replyRow->addWidget(replyCancel);
    m_replyBar->setVisible(false);
    layout->addWidget(m_replyBar);

    m_input = new QTextEdit;
    m_input->setObjectName("messageInput");
    setAcceptDrops(true);
    m_history->setAcceptDrops(false);
    m_input->setAcceptDrops(false);
    m_input->setFixedHeight(54);
    m_input->setPlaceholderText(bc::tr("chat.compose_placeholder"));
    m_input->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_input->installEventFilter(this);
    connect(m_input, &QTextEdit::textChanged, this, &ChatRoomWidget::maybeEmitTyping);
    connect(m_input, &QTextEdit::textChanged, this, &ChatRoomWidget::updateCommandPopup);

    m_sendBtn = new QPushButton(bc::tr("chat.send_button"));
    connect(m_sendBtn, &QPushButton::clicked, this, &ChatRoomWidget::submit);
    m_sendBtn->setObjectName("sendButton");
    m_sendBtn->setIcon(QIcon(":/icons/send.svg"));
    m_sendBtn->setCursor(Qt::PointingHandCursor);
    composeLayout->addWidget(m_input);
    toolbar->addWidget(m_sendBtn);
    composeLayout->addLayout(toolbar);
    layout->addWidget(composer);

    m_cmdPopup = new QListWidget(this);
    m_cmdPopup->setWindowFlags(Qt::Popup);
    m_cmdPopup->setFocusPolicy(Qt::NoFocus);
    m_cmdPopup->hide();
    connect(m_cmdPopup, &QListWidget::itemClicked, this, &ChatRoomWidget::applyCommandPopupItem);
}

ChatRoomWidget::~ChatRoomWidget() = default;

// HTML boje u QTextDocument ostaju fiksne i kada se promeni paleta.
static void adaptChatColors(QTextBrowser *history, QTextBlock first, bool singleBlock) {
    static const QPair<QColor, QColor> colors[] = {
        {"#4774dc", "#a4baff"}, {"#168575", "#70dfc9"}, {"#8292aa", "#a3b5cd"},
        {"#5c6773", "#c3d3e9"}, {"#3f6fb0", "#91c7ff"}, {"#c0392b", "#ff9999"},
        {"#8a6d3b", "#efc48c"}
    };
    const bool dark = history->palette().color(QPalette::Base).lightness() < 128;
    if (singleBlock && !dark) return;
    struct Change { int start, length; QColor color; };
    QList<Change> changes;
    for (auto block = first; block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto part = it.fragment();
            const auto brush = part.charFormat().foreground();
            if (brush.style() != Qt::SolidPattern) continue;
            for (const auto &pair : colors) {
                if (brush.color() == (dark ? pair.first : pair.second)) {
                    changes.append({part.position(), part.length(), dark ? pair.second : pair.first});
                    break;
                }
            }
        }
        if (singleBlock) break;
    }
    if (changes.isEmpty()) return;
    QTextCursor cursor(history->document());
    cursor.beginEditBlock();
    for (const auto &change : changes) {
        cursor.setPosition(change.start);
        cursor.setPosition(change.start + change.length, QTextCursor::KeepAnchor);
        QTextCharFormat format;
        format.setForeground(change.color);
        cursor.mergeCharFormat(format);
    }
    cursor.endEditBlock();
}

static QStringList localAttachments(const QMimeData *data) {
    QStringList paths;
    for (const auto &url : data->urls()) {
        if (!url.isLocalFile()) return {};
        paths.append(url.toLocalFile());
    }
    return paths;
}

void ChatRoomWidget::dragEnterEvent(QDragEnterEvent *event) {
    const auto *data = event->mimeData();
    if (data->hasUrls() ? !localAttachments(data).isEmpty() : data->hasImage())
        event->acceptProposedAction();
}

void ChatRoomWidget::dropEvent(QDropEvent *event) {
    const auto *data = event->mimeData();
    const auto paths = localAttachments(data);
    const auto image = data->hasUrls() ? QImage() : qvariant_cast<QImage>(data->imageData());
    if (paths.isEmpty() && image.isNull()) return;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    emit attachmentsRequested(paths, image);
}

bool ChatRoomWidget::eventFilter(QObject *obj, QEvent *event) {
    if (event->type() == QEvent::Paint && obj == m_history->viewport() && !m_awaitingRead.isEmpty()
        && !m_readTimer.isActive()) m_readTimer.start(100);
    if (obj == m_history && event->type() == QEvent::PaletteChange)
        adaptChatColors(m_history, m_history->document()->begin(), false);
    if (obj == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->matches(QKeySequence::Paste)) {
            const auto *data = QApplication::clipboard()->mimeData();
            if (data && data->hasImage()) {
                const auto image = QApplication::clipboard()->image();
                if (!image.isNull()) {
                    emit attachmentsRequested({}, image);
                    return true;
                }
            }
        }
        if (m_cmdPopup->isVisible()) {
            const int key = ke->key();
            if (key == Qt::Key_Escape) {
                m_cmdPopup->hide();
                return true;
            }
            if (key == Qt::Key_Down) {
                m_cmdPopup->setCurrentRow(qMin(m_cmdPopup->currentRow() + 1, m_cmdPopup->count() - 1));
                return true;
            }
            if (key == Qt::Key_Up) {
                m_cmdPopup->setCurrentRow(qMax(m_cmdPopup->currentRow() - 1, 0));
                return true;
            }
            if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Tab) {
                if (QListWidgetItem *item = m_cmdPopup->currentItem()) applyCommandPopupItem(item);
                return true;
            }
        }
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) &&
            !(ke->modifiers() & Qt::ShiftModifier)) {
            submit();
            return true;
        }
    }
    if (m_findInput && obj == m_findInput && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Escape) {
            closeFindBar();
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            if (ke->modifiers() & Qt::ShiftModifier) findPrevious();
            else findNext();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

// ----------------------------------------------------------------- slash popup
void ChatRoomWidget::updateCommandPopup() {
    const QString text = m_input->toPlainText();
    if (text.startsWith('/') && !text.contains(' ') && !text.contains('\n') && text.size() >= 1) {
        const QString query = text.mid(1).toLower();
        QList<std::pair<QString, QString>> matches;
        for (const auto &c : SLASH_COMMANDS)
            if (c.first.mid(1).toLower().startsWith(query)) matches.append({c.first, c.second});
        if (!matches.isEmpty()) {
            showCommandPopup(matches);
            return;
        }
    }
    m_cmdPopup->hide();
}

void ChatRoomWidget::showCommandPopup(const QList<std::pair<QString, QString>> &matches) {
    m_cmdPopup->clear();
    for (const auto &m : matches) {
        auto *item = new QListWidgetItem(QStringLiteral("%1   —   %2").arg(m.first, bc::tr(m.second)));
        item->setData(Qt::UserRole, m.first);
        m_cmdPopup->addItem(item);
    }
    m_cmdPopup->setCurrentRow(0);
    const int rowH = m_cmdPopup->sizeHintForRow(0) > 0 ? m_cmdPopup->sizeHintForRow(0) : 22;
    const int popupH = qMin(220, rowH * int(matches.size()) + 6);
    const int popupW = qMax(280, m_input->width());
    m_cmdPopup->resize(popupW, popupH);
    const QPoint tl = m_input->mapToGlobal(m_input->rect().topLeft());
    m_cmdPopup->move(tl.x(), tl.y() - popupH);
    m_cmdPopup->show();
}

void ChatRoomWidget::applyCommandPopupItem(QListWidgetItem *item) {
    const QString cmd = item->data(Qt::UserRole).toString();
    m_input->setPlainText(cmd + " ");
    QTextCursor c = m_input->textCursor();
    c.movePosition(QTextCursor::End);
    m_input->setTextCursor(c);
    m_cmdPopup->hide();
    m_input->setFocus();
}

// ----------------------------------------------------------------- voice UI
void ChatRoomWidget::setVoiceRecordingUi(bool recording, int elapsedSeconds) {
    if (recording) {
        m_voiceBtn->setIcon(QIcon());
        m_voiceBtn->setText(QStringLiteral("⏹ %1s").arg(elapsedSeconds));
        m_voiceBtn->setStyleSheet("color: #c0392b; font-weight: bold;");
        m_voiceCancelBtn->setVisible(true);
    } else {
        m_voiceBtn->setText("🎤");
        m_voiceBtn->setIcon(QIcon(":/icons/mic.svg"));
        m_voiceBtn->setStyleSheet(QString());
        m_voiceCancelBtn->setVisible(false);
    }
}

void ChatRoomWidget::setVoiceButtonEnabled(bool enabled) { m_voiceBtn->setEnabled(enabled); }

void ChatRoomWidget::registerSmileyResources() {
    for (const QString &kind : smileys::kinds())
        m_history->document()->addResource(QTextDocument::ImageResource, QUrl("lwsmiley://" + kind),
                                           QVariant::fromValue(smileys::pixmap(kind, smileys::ICON_SIZE)));
}

QStringList ChatRoomWidget::galleryIds() const {
    QStringList ids;
    for (int i = 0; i < m_history->document()->blockCount(); ++i) {
        const auto id = m_blockToMessageId.value(i);
        if (m_imageFullPaths.contains(id) && !m_registry.value(id).deleted) ids.append(id);
    }
    return ids;
}

void ChatRoomWidget::openGallery(const QString &id) {
    const auto ids = galleryIds();
    if (ids.isEmpty()) {
        QMessageBox::information(this, "Galerija", "U ovom razgovoru nema slika.");
        return;
    }
    QList<GalleryImage> images;
    for (const auto &key : ids) {
        const auto &entry = m_registry.value(key);
        const auto thumb = m_history->document()->resource(QTextDocument::ImageResource, QUrl(entry.resourceName));
        images.append({m_imageFullPaths.value(key), entry.text, thumb.value<QPixmap>()});
    }
    ImageViewerDialog dlg(images, id.isEmpty() ? ids.size() - 1 : ids.indexOf(id), this);
    dlg.exec();
}

void ChatRoomWidget::onAnchorClicked(const QUrl &url) {
    const QString href = url.toString();
    if (href.startsWith("lwimg:")) {
        openGallery(href.mid(int(qstrlen("lwimg:"))));
    } else if (href.startsWith("lwvoice:")) {
        toggleVoicePlayback(href.mid(int(qstrlen("lwvoice:"))));
    } else if (url.scheme() == "http" || url.scheme() == "https") {
        QDesktopServices::openUrl(url);
    }
}

// ----------------------------------------------------------------- voice playback
void ChatRoomWidget::toggleVoicePlayback(const QString &id) {
    auto it = m_registry.constFind(id);
    if (it == m_registry.constEnd() || it->kind != "voice" || !it->audioAvailable) return;
    if (m_currentVoiceId == id && m_voicePlayer) {
        if (m_voicePlayer->playbackState() == QMediaPlayer::PlayingState) m_voicePlayer->pause();
        else m_voicePlayer->play();
        return;
    }
    ensureVoicePlayer();
    m_voicePlayer->stop();
    m_currentVoiceId = id;
    m_voicePositionMs = 0;
    m_voicePlayer->setSource(QUrl::fromLocalFile(it->audioPath));
    m_voicePlayer->play();
    renderMessageBlock(id, false);
}

// Reprodukcija se pravi tek pri prvom puštanju (inicijalizacija audio uređaja je spora).
void ChatRoomWidget::ensureVoicePlayer() {
    if (m_voicePlayer) return;
    m_voicePlayer = new QMediaPlayer(this);
    m_voiceOut = new QAudioOutput(this);
    m_voicePlayer->setAudioOutput(m_voiceOut);
    connect(m_voicePlayer, &QMediaPlayer::playbackStateChanged, this, &ChatRoomWidget::onVoiceStateChanged);
}

void ChatRoomWidget::onVoiceStateChanged(QMediaPlayer::PlaybackState state) {
    const QString mid = m_currentVoiceId;
    if (state == QMediaPlayer::PlayingState) m_voiceTimer->start();
    else m_voiceTimer->stop();
    if (state == QMediaPlayer::StoppedState) {
        m_currentVoiceId.clear();
        m_voicePositionMs = 0;
    }
    if (!mid.isEmpty() && m_registry.contains(mid)) renderMessageBlock(mid, false);
}

void ChatRoomWidget::onVoiceTick() {
    if (m_currentVoiceId.isEmpty() || !m_registry.contains(m_currentVoiceId)) {
        m_voiceTimer->stop();
        return;
    }
    m_voicePositionMs = m_voicePlayer ? m_voicePlayer->position() : 0;
    renderMessageBlock(m_currentVoiceId, false);
}

// ----------------------------------------------------------------- typing
void ChatRoomWidget::maybeEmitTyping() {
    if (m_input->toPlainText().trimmed().isEmpty()) return;
    const double now = nowSecs();
    if (now - m_lastTypingSent > TYPING_THROTTLE_SECONDS) {
        m_lastTypingSent = now;
        emit typingRequested();
    }
}

void ChatRoomWidget::showTypingIndicator(const QString &nickname) {
    m_typingLabel->setText(QStringLiteral("%1 kuca…").arg(nickname));
    m_typingHideTimer->start();
}

void ChatRoomWidget::clearTypingIndicator() {
    m_typingLabel->clear();
    m_typingHideTimer->stop();
}

// ----------------------------------------------------------------- find bar
QWidget *ChatRoomWidget::buildFindBar() {
    auto *bar = new QWidget;
    bar->setObjectName("findBar");
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(4, 2, 4, 2);
    row->setSpacing(4);

    m_findInput = new QLineEdit;
    m_findInput->setPlaceholderText(bc::tr("chat.find_placeholder"));
    connect(m_findInput, &QLineEdit::textChanged, this, &ChatRoomWidget::onFindTextChanged);
    m_findInput->installEventFilter(this);

    m_findCount = new QLabel;
    m_findCount->setMinimumWidth(50);

    auto *prev = new QToolButton;
    prev->setText("◀");
    prev->setToolTip(bc::tr("chat.find_prev_tooltip"));
    connect(prev, &QToolButton::clicked, this, &ChatRoomWidget::findPrevious);
    auto *next = new QToolButton;
    next->setText("▶");
    next->setToolTip(bc::tr("chat.find_next_tooltip"));
    connect(next, &QToolButton::clicked, this, &ChatRoomWidget::findNext);
    auto *close = new QToolButton;
    close->setText("✕");
    close->setToolTip(bc::tr("chat.find_close_tooltip"));
    connect(close, &QToolButton::clicked, this, &ChatRoomWidget::closeFindBar);

    row->addWidget(new QLabel("🔍"));
    row->addWidget(m_findInput, 1);
    row->addWidget(m_findCount);
    row->addWidget(prev);
    row->addWidget(next);
    row->addWidget(close);
    return bar;
}

void ChatRoomWidget::toggleFindBar() {
    if (m_findBar->isVisible()) {
        closeFindBar();
    } else {
        m_findBar->setVisible(true);
        m_findInput->setFocus();
        m_findInput->selectAll();
        if (!m_findInput->text().isEmpty()) onFindTextChanged(m_findInput->text());
    }
}

void ChatRoomWidget::openFindBarWith(const QString &text) {
    m_findBar->setVisible(true);
    m_findInput->setText(text);
    m_findInput->setFocus();
}

void ChatRoomWidget::closeFindBar() {
    m_findBar->setVisible(false);
    m_history->setExtraSelections({});
    m_findMatches.clear();
    m_findIdx = -1;
    m_history->setFocus();
}

void ChatRoomWidget::onFindTextChanged(const QString &text) {
    recomputeMatches(text);
    if (!m_findMatches.isEmpty()) {
        gotoMatch(0);
    } else {
        m_findCount->setText(text.isEmpty() ? QString() : QStringLiteral("0/0"));
        m_history->setExtraSelections({});
    }
}

void ChatRoomWidget::recomputeMatches(const QString &text) {
    m_findMatches.clear();
    m_findIdx = -1;
    if (text.isEmpty()) return;
    QTextDocument *doc = m_history->document();
    QTextCursor cursor(doc);
    while (true) {
        cursor = doc->find(text, cursor);
        if (cursor.isNull()) break;
        m_findMatches.append(cursor);
    }
}

void ChatRoomWidget::gotoMatch(int idx) {
    if (m_findMatches.isEmpty()) return;
    const int n = int(m_findMatches.size());
    idx = ((idx % n) + n) % n;
    m_findIdx = idx;
    QList<QTextEdit::ExtraSelection> sels;
    for (int i = 0; i < n; ++i) {
        QTextEdit::ExtraSelection s;
        s.cursor = m_findMatches[i];
        s.format.setBackground(QColor(i == idx ? "#ffb84d" : "#fff3b0"));
        sels.append(s);
    }
    m_history->setExtraSelections(sels);
    m_history->setTextCursor(m_findMatches[idx]);
    m_history->ensureCursorVisible();
    m_findCount->setText(QStringLiteral("%1/%2").arg(idx + 1).arg(n));
}

void ChatRoomWidget::findNext() {
    if (m_findMatches.isEmpty()) recomputeMatches(m_findInput->text());
    if (!m_findMatches.isEmpty()) gotoMatch(m_findIdx + 1);
}

void ChatRoomWidget::findPrevious() {
    if (m_findMatches.isEmpty()) recomputeMatches(m_findInput->text());
    if (!m_findMatches.isEmpty()) gotoMatch(m_findIdx - 1);
}

// ----------------------------------------------------------------- emoji menu
void ChatRoomWidget::showEmojiMenu() {
    QMenu menu(this);
    auto addGrid = [this, &menu](QMenu *sub, const QStringList &items, int cols) {
        auto *gridWidget = new QWidget;
        auto *grid = new QGridLayout(gridWidget);
        grid->setContentsMargins(4, 4, 4, 4);
        grid->setSpacing(2);
        for (int idx = 0; idx < items.size(); ++idx) {
            const QString emoji = items[idx];
            auto *btn = new QToolButton;
            const QString kind = GLYPH_TO_SMILEY_KIND.value(emoji);
            if (!kind.isEmpty()) {
                btn->setIcon(QIcon(smileys::pixmap(kind, 22)));
                btn->setIconSize(QSize(22, 22));
                btn->setToolTip(emoji);
                btn->setStyleSheet("border: none;");
            } else {
                btn->setText(emoji);
                btn->setStyleSheet("font-size: 16px; border: none;");
            }
            connect(btn, &QToolButton::clicked, this, [this, emoji, m = &menu] { insertEmoji(emoji, m); });
            grid->addWidget(btn, idx / cols, idx % cols);
        }
        auto *action = new QWidgetAction(sub);
        action->setDefaultWidget(gridWidget);
        sub->addAction(action);
    };
    addGrid(&menu, {"🙂", "😀", "😉", "😂", "😛", "😎", "😍", "😘",
                    "🤔", "😮", "😅", "😢", "😡", "😴", "🥳", "❤️"}, 8);
    menu.addSeparator();
    for (const auto &cat : EMOJI_CATEGORIES)
        addGrid(menu.addMenu(cat.first), cat.second, 6);
    menu.exec(m_emojiBtn->mapToGlobal(m_emojiBtn->rect().bottomLeft()));
}

void ChatRoomWidget::insertEmoji(const QString &emoji, QMenu *menu) {
    m_input->insertPlainText(emoji);
    menu->close();
    m_input->setFocus();
}

// ----------------------------------------------------------------- reply / submit
void ChatRoomWidget::startReply(const QString &id) {
    auto it = m_registry.constFind(id);
    if (it == m_registry.constEnd() || it->deleted) return;
    m_replyTargetId = id;
    QString snippet = snippetFor(*it);
    if (snippet.size() > REPLY_SNIPPET_MAX) snippet = snippet.left(REPLY_SNIPPET_MAX) + "…";
    m_replyLabel->setText(QStringLiteral("↩️ Odgovor na %1: %2").arg(it->author.isEmpty() ? "?" : it->author, snippet));
    m_replyBar->setVisible(true);
    m_input->setFocus();
}

void ChatRoomWidget::cancelReply() {
    m_replyTargetId.clear();
    m_replyBar->setVisible(false);
}

void ChatRoomWidget::submit() {
    QString text = m_input->toPlainText().trimmed();
    if (text.isEmpty()) return;
    m_input->clear();
    if (text.startsWith('/')) {
        cancelReply();
        emit messageSubmitted(text);
        return;
    }
    text = convertEmoticons(text);
    if (m_boldBtn->isChecked()) text = "**" + text + "**";
    if (m_italicBtn->isChecked()) text = "*" + text + "*";
    if (!m_replyTargetId.isEmpty()) {
        auto it = m_registry.constFind(m_replyTargetId);
        if (it != m_registry.constEnd() && !it->deleted) {
            QString snippet = snippetFor(*it);
            if (snippet.size() > REPLY_SNIPPET_MAX) snippet = snippet.left(REPLY_SNIPPET_MAX) + "…";
            text = QStringLiteral("> %1: %2\n%3").arg(it->author.isEmpty() ? "?" : it->author, snippet, text);
        }
        cancelReply();
    }
    emit messageSubmitted(text);
}

// ----------------------------------------------------------------- append*
QString ChatRoomWidget::appendMessage(const QString &author, const QString &text, bool isSelf, bool isSystem,
                                      const QDateTime &timestamp, const QString &messageIdIn, const QString &senderId) {
    const QDateTime ts = timestamp.isValid() ? timestamp : QDateTime::currentDateTime();
    if (isSystem) {
        const QString safe = renderSmileys(renderBodyWithQuotes(text));
        m_history->append(QStringLiteral("<div style=\"color:#8a95a5; font-style:italic;\">[%1] %2</div>")
                              .arg(ts.toString("HH:mm:ss"), safe));
        m_history->moveCursor(QTextCursor::End);
        return QString();
    }
    const QString id = usableId(messageIdIn);
    if (m_registry.contains(id)) return QString();   // ponovljen ID ne sme da preuzme tuđu poruku
    MessageEntry e;
    e.kind = "message";
    e.author = author;
    e.text = text;
    e.isSelf = isSelf;
    e.timestamp = ts;
    e.senderId = senderId;
    m_registry.insert(id, e);
    renderMessageBlock(id, true);
    if (!isSelf) clearTypingIndicator();
    return id;
}

QString ChatRoomWidget::appendAction(const QString &author, const QString &actionText, const QDateTime &timestamp,
                                     const QString &messageIdIn, const QString &senderId) {
    const QString id = usableId(messageIdIn);
    if (m_registry.contains(id)) return QString();   // ponovljen ID ne sme da preuzme tuđu poruku
    MessageEntry e;
    e.kind = "action";
    e.isSelf = !myClientId.isEmpty() && senderId == myClientId;
    e.author = author;
    e.text = actionText;
    e.timestamp = timestamp.isValid() ? timestamp : QDateTime::currentDateTime();
    e.senderId = senderId;
    m_registry.insert(id, e);
    renderMessageBlock(id, true);
    clearTypingIndicator();
    return id;
}

QString ChatRoomWidget::appendImageMessage(const QString &author, const QString &imagePath, const QString &filenameIn,
                                           bool isSelf, const QDateTime &timestamp, const QString &messageIdIn,
                                           const QString &senderId) {
    const QString id = usableId(messageIdIn);
    if (m_registry.contains(id)) return QString();   // ponovljen ID ne sme da preuzme tuđu poruku
    QString filename = filenameIn;
    if (!imagePath.isEmpty()) {
        if (filename.isEmpty()) filename = QFileInfo(imagePath).fileName();
    } else {
        filename = QStringLiteral("slika");
    }
    const QString resource = "lwimgres://" + id;
    QPixmap thumb = (!imagePath.isEmpty() && QFile::exists(imagePath)) ? QPixmap(imagePath) : QPixmap();
    if (!thumb.isNull()) {
        thumb = thumb.scaled(IMAGE_THUMB_MAX, IMAGE_THUMB_MAX, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_history->document()->addResource(QTextDocument::ImageResource, QUrl(resource), QVariant::fromValue(thumb));
    }
    m_imageFullPaths.insert(id, imagePath);
    MessageEntry e;
    e.kind = "image";
    e.author = author;
    e.text = filename;
    e.isSelf = isSelf;
    e.timestamp = timestamp.isValid() ? timestamp : QDateTime::currentDateTime();
    e.senderId = senderId;
    e.imageAvailable = !thumb.isNull();
    e.resourceName = resource;
    m_registry.insert(id, e);
    renderMessageBlock(id, true);
    if (!isSelf) clearTypingIndicator();
    return id;
}

QString ChatRoomWidget::appendVoiceMessage(const QString &author, const QString &audioPath, int durationMs,
                                           bool isSelf, const QDateTime &timestamp, const QString &messageIdIn,
                                           const QString &senderId) {
    const QString id = usableId(messageIdIn);
    if (m_registry.contains(id)) return QString();   // ponovljen ID ne sme da preuzme tuđu poruku
    MessageEntry e;
    e.kind = "voice";
    e.author = author;
    e.isSelf = isSelf;
    e.timestamp = timestamp.isValid() ? timestamp : QDateTime::currentDateTime();
    e.senderId = senderId;
    e.audioPath = audioPath;
    e.durationMs = durationMs;
    e.audioAvailable = !audioPath.isEmpty() && QFile::exists(audioPath);
    m_registry.insert(id, e);
    renderMessageBlock(id, true);
    if (!isSelf) clearTypingIndicator();
    return id;
}

// ----------------------------------------------------------------- HTML
QString ChatRoomWidget::buildMessageHtml(const QString &id) const {
    const MessageEntry e = m_registry.value(id);
    const QString ts = e.timestamp.toString("HH:mm:ss");

    if (e.deleted) {
        return QStringLiteral("<div style=\"color:#8a95a5;\">🗑️ <span style=\"color:#8a95a5;\">[%1]</span> "
                              "<i>%2 je obrisao/la poruku</i></div>")
            .arg(ts, htmlEscape(e.author));
    }

    const QString edited = e.edited ? QStringLiteral(" <span style=\"color:#8a95a5; font-size:11px;\">(izmenjeno)</span>")
                                    : QString();
    QString inner, wrapperStyle = "margin-top: 14px;";
    const QString nameColor = e.isSelf ? "#4774dc" : "#168575";

    const QString header = QStringLiteral("<b style='color:%1;'>%2</b> &nbsp; "
                                          "<span style='color:#8292aa;font-size:11px;'>%3</span>")
                               .arg(nameColor, htmlEscape(e.author), ts);

    if (e.kind == "action") {
        const QString safe = renderSmileys(processLine(e.text));
        inner = QStringLiteral("<span style=\"color:#8a95a5;\">[%1]</span> * %2 %3%4")
                    .arg(ts, htmlEscape(e.author), safe, edited);
        wrapperStyle = "color:#8a6d3b; font-style:italic;";
    } else if (e.kind == "image") {
        QString img;
        if (e.imageAvailable) {
            img = QStringLiteral("<a href=\"lwimg:%1\" style=\"text-decoration:none;\"><img src=\"%2\" "
                                 "style=\"border:1px solid rgba(0,0,0,0.18); border-radius:4px; margin-top:3px;\"></a>")
                      .arg(id, e.resourceName);
        } else {
            img = QStringLiteral("<i style=\"color:#8a95a5;\">[slika nije dostupna: %1]</i>").arg(htmlEscape(e.text));
        }
        inner = header + "<br>" + img + edited;
    } else if (e.kind == "voice") {
        QString voice;
        if (!e.audioAvailable) {
            voice = "<i style=\"color:#8a95a5;\">[glasovna poruka nije dostupna]</i>";
        } else {
            const QString total = formatDurationMs(e.durationMs);
            const bool active = id == m_currentVoiceId;
            const bool playing = active && m_voicePlayer && m_voicePlayer->playbackState() == QMediaPlayer::PlayingState;
            const QString icon = playing ? "⏸️" : "▶️";
            const QString label = active ? QStringLiteral("%1 Glasovna poruka • %2/%3")
                                               .arg(icon, formatDurationMs(int(m_voicePositionMs)), total)
                                         : QStringLiteral("%1 Glasovna poruka • %2").arg(icon, total);
            voice = QStringLiteral("<a href=\"lwvoice:%1\" style=\"text-decoration:none; "
                                   "background-color: rgba(148,164,184,0.18); padding:3px 10px; border-radius:12px; "
                                   "display:inline-block; margin-top:3px;\">%2</a>").arg(id, label);
        }
        inner = header + "<br>" + voice + edited;
    } else {
        const QString safe = renderSmileys(renderBodyWithQuotes(e.text));
        inner = header + "<br>" + safe + edited;
    }

    if (!e.deliveredTo.isEmpty()) {
        QString receipt;
        if (isPrivate) {
            const bool media = e.kind == "image" || e.kind == "voice";
            receipt = e.readBy.isEmpty() ? "✓ Isporučeno" : (media ? "✓✓ Viđeno" : "✓✓ Pročitano");
        } else receipt = QStringLiteral("✓ %1  ·  ✓✓ %2").arg(e.deliveredTo.size()).arg(e.readBy.size());
        inner += QStringLiteral(" &nbsp; <span style='font-size:11px;color:%1;'>%2</span>")
                     .arg(e.readBy.isEmpty() ? "#8292aa" : "#168575", receipt);
    }
    if (e.pinned) inner = QStringLiteral("<span title=\"Zakačena poruka\">📌</span> ") + inner;
    const QString reacts = reactionsHtml(e);
    if (!reacts.isEmpty()) inner += "<br>" + reacts;

    const QString styleAttr = wrapperStyle.isEmpty() ? QString() : QStringLiteral(" style=\"%1\"").arg(wrapperStyle);
    return QStringLiteral("<div%1>%2</div>").arg(styleAttr, inner);
}

QString ChatRoomWidget::reactionsHtml(const MessageEntry &e) const {
    QString out;
    for (const auto &r : e.reactions) {
        if (r.second.isEmpty()) continue;
        out += QStringLiteral("<span style=\"background-color: rgba(148,164,184,0.18); border-radius: 8px; "
                              "padding: 1px 7px; margin-right: 4px; font-size: 12px;\">%1 %2</span>")
                   .arg(htmlEscape(r.first)).arg(r.second.size());
    }
    return out;
}

void ChatRoomWidget::applyReceipt(const QString &sender, const QString &id, bool read) {
    auto it = m_registry.find(id);
    if (sender.isEmpty() || sender == myClientId || it == m_registry.end() || !it->isSelf || it->deleted) return;
    if (read ? it->readBy.contains(sender) : it->deliveredTo.contains(sender)) return;
    it->deliveredTo.insert(sender);
    if (read) it->readBy.insert(sender);
    renderMessageBlock(id, false);
}

QJsonArray ChatRoomWidget::reactionsToJson(const QString &id) const {
    QJsonArray out;
    for (const auto &r : m_registry.value(id).reactions)
        out.append(QJsonObject{{"emoji", r.first}, {"users", QJsonArray::fromStringList(r.second.values())}});
    return out;
}

void ChatRoomWidget::restoreState(const QString &id, const QJsonObject &entry) {
    auto it = m_registry.find(id);
    if (it == m_registry.end()) return;
    it->edited = entry.value("edited").toBool();
    it->deleted = entry.value("deleted").toBool();
    it->reactions.clear();
    for (const auto &v : entry.value("reactions").toArray()) {
        QSet<QString> users;
        for (const auto &u : v.toObject().value("users").toArray()) users.insert(u.toString());
        it->reactions.append({v.toObject().value("emoji").toString(), users});
    }
    if (entry.value("pinned").toBool() && !it->deleted) togglePin(id, true);
    else if (it->edited || it->deleted || !it->reactions.isEmpty()) renderMessageBlock(id, false);
}

void ChatRoomWidget::trackRead(const QString &id) {
    if (id.isEmpty()) return;
    m_awaitingRead.insert(id);
    if (!m_readTimer.isActive()) m_readTimer.start(100);
}

void ChatRoomWidget::checkVisibleMessages() {
    if (!isVisible() || !isActiveWindow() || window()->isMinimized()) return;
    const auto rect = m_history->viewport()->rect();
    auto block = m_history->cursorForPosition(rect.topLeft()).block();
    const int last = m_history->cursorForPosition(rect.bottomRight()).blockNumber();
    for (; block.isValid() && block.blockNumber() <= last; block = block.next()) {
        const QString id = m_blockToMessageId.value(block.blockNumber());
        if (!m_awaitingRead.remove(id)) continue;
        const auto it = m_registry.constFind(id);
        if (it != m_registry.cend() && !it->deleted && !it->isSelf)
            emit messageVisible(it->senderId, id);
    }
}

void ChatRoomWidget::clearConversation() {
    m_awaitingRead.clear();
    m_readTimer.stop();
    m_findMatches.clear();
    m_registry.clear();
    m_blockToMessageId.clear();
    m_imageFullPaths.clear();
    m_pinnedIds.clear();
    m_pinBanner->hide();
    cancelReply();
    m_history->clear();
    registerSmileyResources();
}

void ChatRoomWidget::renderMessageBlock(const QString &id, bool isNew) {
    const QString html = buildMessageHtml(id);
    MessageEntry &e = m_registry[id];
    if (isNew) {
        m_history->append(html);
        const int blockNum = m_history->document()->blockCount() - 1;
        e.blockNumber = blockNum;
        m_blockToMessageId.insert(blockNum, id);
        m_history->moveCursor(QTextCursor::End);
    } else {
        if (e.blockNumber < 0) return;
        QTextBlock block = m_history->document()->findBlockByNumber(e.blockNumber);
        if (!block.isValid()) return;
        QTextCursor cursor(block);
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        cursor.insertHtml(html);
    }
    adaptChatColors(m_history, m_history->document()->findBlockByNumber(e.blockNumber), true);
}

// ----------------------------------------------------------------- reactions / edit / delete / pin
QString ChatRoomWidget::toggleReaction(const QString &id, const QString &emoji, const QString &reactor) {
    auto it = m_registry.find(id);
    if (it == m_registry.end() || emoji.isEmpty() || emoji.size() > 16) return QString();
    auto &reactions = it->reactions;

    bool alreadyHas = false;
    for (const auto &r : reactions)
        if (r.first == emoji && r.second.contains(reactor)) alreadyHas = true;

    for (auto &r : reactions) r.second.remove(reactor);

    QString result;
    if (!alreadyHas) {
        bool found = false;
        for (auto &r : reactions)
            if (r.first == emoji) { r.second.insert(reactor); found = true; break; }
        if (!found) reactions.append({emoji, QSet<QString>{reactor}});
        result = emoji;
    }
    for (int i = int(reactions.size()) - 1; i >= 0; --i)
        if (reactions[i].second.isEmpty()) reactions.removeAt(i);

    renderMessageBlock(id, false);
    return result;
}

bool ChatRoomWidget::editMessage(const QString &id, const QString &newText, const QString &editorId) {
    auto it = m_registry.find(id);
    if (it == m_registry.end() || it->deleted) return false;
    if (it->senderId != editorId) return false;
    it->text = newText;
    it->edited = true;
    renderMessageBlock(id, false);
    return true;
}

bool ChatRoomWidget::deleteMessage(const QString &id, const QString &deleterId) {
    auto it = m_registry.find(id);
    if (it == m_registry.end() || it->deleted) return false;
    if (it->senderId != deleterId) return false;
    it->deleted = true;
    it->reactions.clear();
    if (it->pinned) togglePin(id, false);
    renderMessageBlock(id, false);
    return true;
}

void ChatRoomWidget::togglePin(const QString &id, bool pinned) {
    auto it = m_registry.find(id);
    if (it == m_registry.end()) return;
    it->pinned = pinned;
    if (pinned) {
        if (!m_pinnedIds.contains(id)) m_pinnedIds.append(id);
    } else {
        m_pinnedIds.removeAll(id);
    }
    renderMessageBlock(id, false);
    refreshPinBanner();
}

void ChatRoomWidget::refreshPinBanner() {
    while (m_pinBannerLayout->count()) {
        QLayoutItem *item = m_pinBannerLayout->takeAt(0);
        if (QWidget *w = item->widget()) w->deleteLater();
        delete item;
    }
    QStringList valid;
    for (const QString &id : std::as_const(m_pinnedIds))
        if (m_registry.contains(id)) valid << id;
    m_pinnedIds = valid;
    if (valid.isEmpty()) {
        m_pinBanner->setVisible(false);
        return;
    }
    m_pinBanner->setVisible(true);

    const int MAX_SHOWN = 3;
    for (int i = qMax(0, int(valid.size()) - MAX_SHOWN); i < valid.size(); ++i) {
        const QString id = valid[i];
        const MessageEntry &e = m_registry[id];
        QString snippet = snippetFor(e);
        if (snippet.size() > 70) snippet = snippet.left(70) + "…";
        auto *row = new QWidget;
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(2, 0, 2, 0);
        rl->setSpacing(4);
        auto *jump = new QToolButton;
        jump->setText(QStringLiteral("📌 %1: %2").arg(e.author.isEmpty() ? "?" : e.author, snippet));
        jump->setAutoRaise(true);
        jump->setToolTip(bc::tr("chat.pin_jump_tooltip"));
        connect(jump, &QToolButton::clicked, this, [this, id] { scrollToMessage(id); });
        rl->addWidget(jump, 1);
        auto *unpin = new QToolButton;
        unpin->setText("✕");
        unpin->setAutoRaise(true);
        unpin->setToolTip(bc::tr("chat.unpin_tooltip"));
        connect(unpin, &QToolButton::clicked, this, [this, id] { emit pinRequested(id, false); });
        rl->addWidget(unpin);
        m_pinBannerLayout->addWidget(row);
    }
}

bool ChatRoomWidget::scrollToMessage(const QString &id) {
    auto it = m_registry.constFind(id);
    if (it == m_registry.constEnd() || it->blockNumber < 0) return false;
    QTextBlock block = m_history->document()->findBlockByNumber(it->blockNumber);
    if (!block.isValid()) return false;
    m_history->setTextCursor(QTextCursor(block));
    m_history->ensureCursorVisible();

    QTextCursor sc(block);
    sc.movePosition(QTextCursor::StartOfBlock);
    sc.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    QTextEdit::ExtraSelection sel;
    sel.cursor = sc;
    sel.format.setBackground(QColor("#ffb84d"));
    m_history->setExtraSelections({sel});
    QPointer<QTextBrowser> hist(m_history);
    QTimer::singleShot(1500, this, [hist] { if (hist) hist->setExtraSelections({}); });
    return true;
}

void ChatRoomWidget::startEditMessage(const QString &id) {
    auto it = m_registry.constFind(id);
    if (it == m_registry.constEnd()) return;
    bool ok = false;
    QString nt = QInputDialog::getMultiLineText(this, QStringLiteral("Izmeni poruku"), QStringLiteral("Novi tekst:"),
                                                it->text, &ok);
    nt = nt.trimmed();
    if (ok && !nt.isEmpty() && nt != it->text) {
        if (editMessage(id, nt, myClientId)) emit editRequested(id, nt);
    }
}

void ChatRoomWidget::startDeleteMessage(const QString &id) {
    const auto reply = QMessageBox::question(this, QStringLiteral("Izbriši poruku"),
                                             QStringLiteral("Da li sigurno želiš da izbrišeš ovu poruku?"),
                                             QMessageBox::Yes | QMessageBox::No);
    if (reply == QMessageBox::Yes && deleteMessage(id, myClientId)) emit deleteRequested(id);
}

// ----------------------------------------------------------------- context menu
void ChatRoomWidget::showHistoryContextMenu(const QPoint &pos) {
    QTextCursor selCursor = m_history->textCursor();
    const bool hasSel = selCursor.hasSelection();
    QString blockText, clickedId;
    if (!hasSel) {
        QTextCursor c = m_history->cursorForPosition(pos);
        const int blockNum = c.blockNumber();
        c.select(QTextCursor::BlockUnderCursor);
        blockText = normalizeQtText(c.selectedText());
        clickedId = m_blockToMessageId.value(blockNum);
    }

    QMenu menu(this);
    QAction *quote = nullptr;
    if (hasSel) quote = menu.addAction("🗨️  Citiraj izabrano");
    else if (!blockText.isEmpty()) quote = menu.addAction("🗨️  Citiraj ovu poruku");

    QHash<QAction *, QString> reactMap;
    QAction *reply = nullptr, *pin = nullptr, *edit = nullptr, *del = nullptr;
    if (!clickedId.isEmpty()) {
        auto it = m_registry.constFind(clickedId);
        if (it != m_registry.constEnd() && !it->deleted) {
            QMenu *react = menu.addMenu("😀  Reaguj emojijem");
            for (const QString &emoji : QStringList{"👍", "❤️", "😂", "😮", "😢", "🎉"}) reactMap.insert(react->addAction(emoji), emoji);
            reply = menu.addAction("↩️  Odgovori");
            pin = menu.addAction(it->pinned ? "📌  Otkači poruku" : "📌  Zakači poruku");
            if (!myClientId.isEmpty() && it->senderId == myClientId) {
                menu.addSeparator();
                edit = menu.addAction("✏️  Izmeni poruku");
                del = menu.addAction("🗑️  Izbriši poruku");
            }
        }
    }
    QAction *copy = menu.addAction("📋  Kopiraj");
    copy->setEnabled(hasSel);

    QAction *chosen = menu.exec(m_history->mapToGlobal(pos));
    if (!chosen) return;
    if (quote && chosen == quote) {
        insertQuote(hasSel ? normalizeQtText(selCursor.selectedText()) : blockText);
    } else if (reactMap.contains(chosen)) {
        emit reactionRequested(clickedId, reactMap.value(chosen));
    } else if (chosen == reply) {
        startReply(clickedId);
    } else if (chosen == pin) {
        emit pinRequested(clickedId, !m_registry.value(clickedId).pinned);
    } else if (chosen == edit) {
        startEditMessage(clickedId);
    } else if (chosen == del) {
        startDeleteMessage(clickedId);
    } else if (chosen == copy) {
        QApplication::clipboard()->setText(normalizeQtText(selCursor.selectedText()));
    }
}

void ChatRoomWidget::insertQuote(const QString &rawIn) {
    const QString raw = rawIn.trimmed();
    if (raw.isEmpty()) return;
    QStringList quoted;
    for (const QString &line : raw.split('\n')) quoted << (line.trimmed().isEmpty() ? QStringLiteral(">") : "> " + line);
    const QString block = quoted.join('\n') + "\n";
    QString current = m_input->toPlainText();
    if (!current.isEmpty() && !current.endsWith('\n')) current += "\n";
    m_input->setPlainText(current + block);
    QTextCursor c = m_input->textCursor();
    c.movePosition(QTextCursor::End);
    m_input->setTextCursor(c);
    m_input->setFocus();
}

// ===================================================================== ChatTabWidget
ChatTabWidget::ChatTabWidget(const QString &mainChannelName, const QString &myClientId, QWidget *parent)
    : QTabWidget(parent), m_mainName(mainChannelName), m_myId(myClientId) {
    setTabsClosable(true);
    connect(this, &QTabWidget::tabCloseRequested, this, &ChatTabWidget::onTabCloseRequested);
    connect(this, &QTabWidget::currentChanged, this, &ChatTabWidget::onCurrentChanged);

    m_recorder = new VoiceRecorder(this);
    connect(m_recorder, &VoiceRecorder::recordingStarted, this, &ChatTabWidget::onRecorderStarted);
    connect(m_recorder, &VoiceRecorder::tick, this, &ChatTabWidget::onRecorderTick);
    connect(m_recorder, &VoiceRecorder::recordingStopped, this, &ChatTabWidget::onRecorderStopped);
    connect(m_recorder, &VoiceRecorder::recordingError, this, &ChatTabWidget::onRecorderError);

    m_mainRoom = addChannel(mainChannelName, false);
}

void ChatTabWidget::wireCommon(ChatRoomWidget *room, const QString &target) {
    connect(room, &ChatRoomWidget::messageVisible, this, [this, room, target](const QString &sender, const QString &id) {
        emit messageVisible(sender, room->isPrivate ? QString() : target, id);
    });
    connect(room, &ChatRoomWidget::attachmentsRequested, this, [this, room, target](const QStringList &paths, const QImage &image) {
        emit attachmentsRequested(target, room->isPrivate, paths, image);
    });
    connect(room, &ChatRoomWidget::fileSendRequested, this, [this, target] { emit fileSendRequested(target); });
    connect(room, &ChatRoomWidget::imageSendRequested, this, [this, target] { emit imageSendRequested(target); });
    connect(room, &ChatRoomWidget::voiceToggleRequested, this, [this, room, target] { onVoiceToggle(room, target); });
    connect(room, &ChatRoomWidget::voiceCancelRequested, this, &ChatTabWidget::onVoiceCancel);
}

ChatRoomWidget *ChatTabWidget::addChannel(const QString &name, bool closable) {
    if (m_rooms.contains(name)) return m_rooms.value(name);
    auto *room = new ChatRoomWidget(name);
    room->myClientId = m_myId;
    connect(room, &ChatRoomWidget::messageSubmitted, this, [this, name](const QString &t) { emit messageSubmitted(name, t); });
    wireCommon(room, name);
    connect(room, &ChatRoomWidget::clearRequested, this, [this, name] { emit channelClearRequested(name); });
    connect(room, &ChatRoomWidget::reactionRequested, this,
            [this, name](const QString &m, const QString &e) { emit channelReactionRequested(name, m, e); });
    connect(room, &ChatRoomWidget::editRequested, this,
            [this, name](const QString &m, const QString &t) { emit channelEditRequested(name, m, t); });
    connect(room, &ChatRoomWidget::deleteRequested, this,
            [this, name](const QString &m) { emit channelDeleteRequested(name, m); });
    connect(room, &ChatRoomWidget::pinRequested, this,
            [this, name](const QString &m, bool p) { emit channelPinRequested(name, m, p); });
    connect(room, &ChatRoomWidget::typingRequested, this, [this, name] { emit channelTypingRequested(name); });
    const int idx = addTab(room, name);
    if (!closable) tabBar()->setTabButton(idx, QTabBar::RightSide, nullptr);
    m_rooms.insert(name, room);
    m_baseTitles.insert(room, name);
    return room;
}

ChatRoomWidget *ChatTabWidget::openPrivateChat(const QString &clientId, const QString &displayName, bool switchTo) {
    if (m_privateTabs.contains(clientId)) {
        if (switchTo) setCurrentWidget(m_privateTabs.value(clientId));
        return m_privateTabs.value(clientId);
    }
    auto *room = new ChatRoomWidget(displayName, true);
    room->myClientId = m_myId;
    connect(room, &ChatRoomWidget::messageSubmitted, this,
            [this, clientId](const QString &t) { emit privateMessageSubmitted(clientId, t); });
    wireCommon(room, clientId);
    connect(room, &ChatRoomWidget::clearRequested, this, [this, clientId] { emit privateClearRequested(clientId); });
    connect(room, &ChatRoomWidget::reactionRequested, this,
            [this, clientId](const QString &m, const QString &e) { emit privateReactionRequested(clientId, m, e); });
    connect(room, &ChatRoomWidget::editRequested, this,
            [this, clientId](const QString &m, const QString &t) { emit privateEditRequested(clientId, m, t); });
    connect(room, &ChatRoomWidget::deleteRequested, this,
            [this, clientId](const QString &m) { emit privateDeleteRequested(clientId, m); });
    connect(room, &ChatRoomWidget::pinRequested, this,
            [this, clientId](const QString &m, bool p) { emit privatePinRequested(clientId, m, p); });
    connect(room, &ChatRoomWidget::typingRequested, this, [this, clientId] { emit privateTypingRequested(clientId); });
    const QString title = "💬 " + displayName;
    const int idx = addTab(room, title);
    m_privateTabs.insert(clientId, room);
    m_baseTitles.insert(room, title);
    if (switchTo) setCurrentIndex(idx);
    return room;
}

ChatRoomWidget *ChatTabWidget::getOrCreatePrivateChat(const QString &clientId, const QString &displayName,
                                                      bool switchTo) {
    if (ChatRoomWidget *r = m_privateTabs.value(clientId, nullptr)) return r;
    return openPrivateChat(clientId, displayName, switchTo);
}

bool ChatTabWidget::currentRoomInfo(QString *scope, QString *key, QString *label) const {
    QWidget *w = currentWidget();
    if (!w) return false;
    for (auto it = m_rooms.begin(); it != m_rooms.end(); ++it)
        if (it.value() == w) { *scope = "channel"; *key = it.key(); *label = it.key(); return true; }
    for (auto it = m_privateTabs.begin(); it != m_privateTabs.end(); ++it)
        if (it.value() == w) { *scope = "private"; *key = it.key(); *label = it.value()->title; return true; }
    return false;
}

// ----------------------------------------------------------------- voice coordination
void ChatTabWidget::onVoiceToggle(ChatRoomWidget *room, const QString &target) {
    if (m_recorder->isRecording()) {
        if (m_recRoom && m_recTarget == target) m_recorder->stop();
        return;
    }
    m_recRoom = room;
    m_recTarget = target;
    m_recorder->start();
}

void ChatTabWidget::onVoiceCancel() {
    m_recorder->cancel();
    if (m_recRoom) {
        m_recRoom->setVoiceRecordingUi(false);
        setOtherVoiceButtonsEnabled(m_recRoom, true);
    }
    m_recRoom = nullptr;
    m_recTarget.clear();
}

void ChatTabWidget::onRecorderStarted() {
    if (!m_recRoom) return;
    m_recRoom->setVoiceRecordingUi(true, 0);
    setOtherVoiceButtonsEnabled(m_recRoom, false);
}

void ChatTabWidget::onRecorderTick(int seconds) {
    if (m_recRoom) m_recRoom->setVoiceRecordingUi(true, seconds);
}

void ChatTabWidget::onRecorderStopped(const QString &path, int durationMs) {
    if (!m_recRoom) return;
    ChatRoomWidget *room = m_recRoom;
    const QString target = m_recTarget;
    room->setVoiceRecordingUi(false);
    setOtherVoiceButtonsEnabled(room, true);
    m_recRoom = nullptr;
    m_recTarget.clear();
    emit voiceMessageReady(target, path, durationMs);
}

void ChatTabWidget::onRecorderError(const QString &message) {
    if (m_recRoom) {
        m_recRoom->setVoiceRecordingUi(false);
        setOtherVoiceButtonsEnabled(m_recRoom, true);
    }
    m_recRoom = nullptr;
    m_recTarget.clear();
    emit voiceRecordingFailed(message);
}

void ChatTabWidget::setOtherVoiceButtonsEnabled(ChatRoomWidget *except, bool enabled) {
    for (ChatRoomWidget *r : std::as_const(m_rooms)) if (r != except) r->setVoiceButtonEnabled(enabled);
    for (ChatRoomWidget *r : std::as_const(m_privateTabs)) if (r != except) r->setVoiceButtonEnabled(enabled);
}

// ----------------------------------------------------------------- unread
void ChatTabWidget::markUnread(ChatRoomWidget *room, bool mentioned) {
    if (!room) return;
    const QString cur = m_unread.value(room);
    if (mentioned) m_unread.insert(room, "mention");
    else if (cur != "mention") m_unread.insert(room, "unread");
    refreshTabLabel(room);
}

void ChatTabWidget::refreshTabLabel(QWidget *room) {
    const int idx = indexOf(room);
    if (idx < 0) return;
    const QString base = m_baseTitles.contains(room) ? m_baseTitles.value(room) : tabText(idx);
    const QString state = m_unread.value(room);
    if (state == "mention") setTabText(idx, "🔴 " + base);
    else if (state == "unread") setTabText(idx, "🔵 " + base);
    else setTabText(idx, base);
}

void ChatTabWidget::onCurrentChanged(int index) {
    QWidget *w = widget(index);
    if (w && m_unread.contains(w)) {
        m_unread.remove(w);
        refreshTabLabel(w);
    }
}

void ChatTabWidget::onTabCloseRequested(int index) {
    QWidget *w = widget(index);
    if (!w) return;
    if (w == m_recRoom) onVoiceCancel();
    for (auto it = m_privateTabs.begin(); it != m_privateTabs.end();) {
        if (it.value() == w) it = m_privateTabs.erase(it);
        else ++it;
    }
    for (auto it = m_rooms.begin(); it != m_rooms.end();) {
        if (it.value() == w && it.key() != m_mainName) it = m_rooms.erase(it);
        else ++it;
    }
    m_baseTitles.remove(w);
    m_unread.remove(w);
    removeTab(index);
    w->deleteLater();
}

} // namespace bc
