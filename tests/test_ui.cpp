#include <QtTest>
#include <QTemporaryDir>
#include <QProcess>
#include <QMenu>
#include <QClipboard>
#include <QDropEvent>
#include <QMimeData>
#include <QMessageBox>

#include "config/Constants.h"
#include "config/Settings.h"
#include "core/I18n.h"
#include "core/ZipWriter.h"
#include "ui/ChatWidget.h"
#include "ui/GlobalSearchDialog.h"
#include "ui/MainWindow.h"
#include "ui/ThemeManager.h"
#include "ui/UserInfoDialog.h"
#include "ui/UserListWidget.h"
#include "ui/ImageViewerDialog.h"
#include "ui/MessageBoardWidget.h"
#include "ui/SettingsDialog.h"
#include "ui/Smileys.h"
#include "ui/TextFormat.h"

using namespace bc;
using namespace bc::textfmt;

class TestUi : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    MainWindow *w = nullptr;

    static QString plain(ChatRoomWidget *r) { return r->historyView()->toPlainText(); }

private slots:
    void initTestCase() {
        QVERIFY(m_home.isValid());
        qputenv("HOME", m_home.path().toUtf8());
        qputenv("XDG_CONFIG_HOME", (m_home.path() + "/cfg").toUtf8());
        settings().setNickname("Tester");
        settings().setLanguage("sr");
        settings().setSaveChatHistory(true);
        settings().setAutoAwayEnabled(true);
        settings().setAutoAwayMinutes(1);
        settings().setSoundEnabled(false);
        settings().setToggleHotkey("");
        i18n::setLanguage("sr");
        w = new MainWindow;
        w->show();
        QTest::qWait(50);
    }
    void cleanupTestCase() { delete w; w = nullptr; }

    // ------------------------------------------------------------ smajliji / tekst
    void smileys_all_render() {
        QVERIFY(smileys::kinds().size() >= 31);
        for (const QString &k : smileys::kinds()) {
            const QPixmap p = smileys::pixmap(k, 18);
            QVERIFY2(!p.isNull(), qPrintable(k));
        }
        for (auto it = GLYPH_TO_SMILEY_KIND.begin(); it != GLYPH_TO_SMILEY_KIND.end(); ++it)
            QVERIFY2(smileys::kinds().contains(it.value()), qPrintable(it.key()));
    }
    void render_smileys_and_text() {
        QCOMPARE(convertEmoticons("Vidimo se :) <3"), QString("Vidimo se 🙂 ❤️"));
        const QString r = renderSmileys("Hej 🙂 kako si?");
        QVERIFY(r.contains("lwsmiley://smile"));
        QVERIFY(!r.contains("🙂"));
        QCOMPARE(renderSmileys("obicna poruka"), QString("obicna poruka"));
        const QString other = renderSmileys("x 🚀 y");
        QVERIFY(!other.contains("<img"));
        QVERIFY(other.contains("font-size:"));
        QCOMPARE(htmlEscape("<a&\"b'>"), QString("&lt;a&amp;&quot;b&#x27;&gt;"));
        QVERIFY(processLine("**bold** i *it*").contains("<b>"));
        QVERIFY(processLine("http://example.com/x").contains("<a href"));
        QCOMPARE(formatDurationMs(65000), QString("1:05"));
        QVERIFY(textMentionsEveryone("hej @everyone!"));
        QVERIFY(!textMentionsEveryone("mail@everyonex"));
    }

    // ------------------------------------------------------------ ChatRoomWidget
    void dark_profile_and_history() {
        ThemeManager themes;
        QVERIFY(themes.applyTheme("light_default"));
        ChatRoomWidget room("Test");
        room.show();
        room.appendMessage("Ana", "Hello 🙂");
        auto *history = room.historyView();
        auto cursor = history->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(3, QTextCursor::KeepAnchor);
        history->setTextCursor(cursor);
        const auto text = history->toPlainText();
        const auto light = cursor.charFormat().foreground().color();
        QVERIFY(themes.applyTheme("dark_nord"));
        QTRY_VERIFY(cursor.charFormat().foreground().color().lightness() > light.lightness());
        QCOMPARE(history->textCursor().selectedText(), QString("Ana"));
        QCOMPARE(history->toPlainText(), text);
        UserInfoDialog profile("Ana", {{"nickname", "<Ana>"}, {"status", "online"}});
        auto *name = profile.findChild<QLabel *>("profileName");
        QVERIFY(name);
        QCOMPARE(name->textFormat(), Qt::PlainText);
        QCOMPARE(name->text(), QString("<Ana>"));
        QVERIFY(themes.applyTheme("light_default"));
        QTRY_COMPARE(cursor.charFormat().foreground().color(), light);
    }

    void restore_existing_window() {
        const auto original = w->windowState();
        w->showMaximized();
        w->hide();
        w->showAndRaise();
        QVERIFY(w->isVisible());
        QVERIFY(w->isMaximized());
        w->showMinimized();
        w->showAndRaise();
        QVERIFY(!w->isMinimized());
        QVERIFY(w->isMaximized());
        w->setWindowState(original);
    }

    void receipt_order_and_visibility() {
        ChatRoomWidget room("Ana", true);
        room.myClientId = "me";
        auto id = room.appendMessage("Ja", "poruka", true, false, {}, "msg", "me");
        room.applyReceipt("ana", id, false);
        QVERIFY(plain(&room).contains("Isporučeno"));
        room.applyReceipt("ana", id, true);
        room.applyReceipt("ana", id, false);
        QVERIFY(plain(&room).contains("Pročitano"));
        QCOMPARE(room.registry().value(id).readBy.size(), 1);
        auto incoming = room.appendMessage("Ana", "odgovor", false, false, {}, "incoming", "ana");
        room.applyReceipt("ana", incoming, true);
        QVERIFY(room.registry().value(incoming).readBy.isEmpty());
        QSignalSpy visible(&room, &ChatRoomWidget::messageVisible);
        room.trackRead(incoming);
        QTest::qWait(160);
        QCOMPARE(visible.count(), 0);
        room.show();
        room.activateWindow();
        QTRY_COMPARE(visible.count(), 1);
        QCOMPARE(visible.first().at(1).toString(), incoming);
        room.historyView()->viewport()->update();
        QTest::qWait(150);
        QCOMPARE(visible.count(), 1);
    }

    void channel_receipts_are_scoped() {
        auto *room = w->chatTabs()->mainRoom();
        const auto id = room->appendMessage("Ja", "proba potvrde", true);
        emit w->network()->receiptReceived("a", "other", id, true);
        QVERIFY(room->registry().value(id).readBy.isEmpty());
        emit w->network()->receiptReceived("a", MAIN_CHANNEL, id, true);
        emit w->network()->receiptReceived("a", MAIN_CHANNEL, id, true);
        emit w->network()->receiptReceived("b", MAIN_CHANNEL, id, false);
        QCOMPARE(room->registry().value(id).deliveredTo.size(), 2);
        QCOMPARE(room->registry().value(id).readBy.size(), 1);
        QVERIFY(plain(room).contains("✓✓ 1"));
    }

    void favorites_follow_identity() {
        UserManager users("self");
        UserListWidget list(&users, "Self");
        users.upsertPeer("a", "Ana", "127.0.0.1", 1234);
        users.upsertPeer("b", "Boris", "127.0.0.1", 1235);
        list.toggleFavorite("b");
        QCOMPARE(list.row(list.itemFor("b")), 1);
        UserListWidget again(&users);
        QVERIFY(again.isFavorite("b"));
        users.upsertPeer("b", "Bob", "127.0.0.1", 1235);
        QVERIFY(again.itemFor("b")->text().startsWith("★"));
        again.toggleFavorite("b");
        QVERIFY(!again.isFavorite("b"));
    }

    void room_gallery() {
        ChatRoomWidget room("Slike");
        const auto path = m_home.filePath("test-gallery.png");
        QPixmap pix(80, 50);
        pix.fill(Qt::green);
        QVERIFY(pix.save(path));
        room.appendImageMessage("Ana", path, "a.png", false, {}, "a", "ana");
        room.appendMessage("Ana", "tekst");
        room.appendImageMessage("Ana", path, "b.png", false, {}, "b", "ana");
        QCOMPARE(room.galleryIds(), QStringList({"a","b"}));
        ImageViewerDialog gallery({{path, "a.png", pix}, {path, "b.png", pix}}, 0);
        gallery.show();
        QTRY_VERIFY(gallery.isActiveWindow());
        QVERIFY(gallery.imageLoaded());
        QTest::keyClick(&gallery, Qt::Key_Right);
        QCOMPARE(gallery.windowTitle(), QString("b.png"));
        QTest::keyClick(&gallery, Qt::Key_Left);
        QCOMPARE(gallery.windowTitle(), QString("a.png"));
        QTest::keyClick(&gallery, Qt::Key_F11);
        QTRY_VERIFY(gallery.isFullScreen());
        QTest::keyClick(&gallery, Qt::Key_F11);
        QTRY_VERIFY(!gallery.isFullScreen());
        QVERIFY(room.deleteMessage("a", "ana"));
        QCOMPARE(room.galleryIds(), QStringList({"b"}));
        room.clearConversation();
        QVERIFY(room.galleryIds().isEmpty());
    }

    void notification_preview() {
        QCOMPARE(notificationPreview("jedan\n  dva"), QString("jedan dva"));
        const QString prefix(139, 'a');
        QCOMPARE(notificationPreview(prefix + "🙂 kraj"), prefix + "…");
        QCOMPARE(notificationPreview(prefix + "e\u0301 kraj"), prefix + "…");
    }

    void attachment_input() {
        ChatRoomWidget room("Test");
        room.show();
        auto *input = room.inputEdit();
        QSignalSpy attachments(&room, &ChatRoomWidget::attachmentsRequested);
        auto *clipboard = QApplication::clipboard();
        clipboard->setText("nacrt");
        QTest::keyClick(input, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(input->toPlainText(), "nacrt");
        QCOMPARE(attachments.count(), 0);
        QImage image(20, 12, QImage::Format_ARGB32);
        image.fill(Qt::red);
        clipboard->setImage(image);
        QTest::keyClick(input, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(attachments.count(), 1);
        QCOMPARE(attachments.first().at(1).value<QImage>().size(), image.size());
        QCOMPARE(input->toPlainText(), "nacrt");
        clipboard->clear();
        QMimeData data;
        const QStringList paths = {m_home.filePath("č.txt"), m_home.filePath("image.png")};
        data.setUrls({QUrl::fromLocalFile(paths.first()), QUrl::fromLocalFile(paths.last())});
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&room, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&room, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(attachments.count(), 2);
        QCOMPARE(attachments.last().first().toStringList(), paths);
        data.setUrls({QUrl("https://example.org/remote.png")});
        QDragEnterEvent remote(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&room, &remote);
        QVERIFY(!remote.isAccepted());
    }

    void confirm_clipboard_image() {
        w->userManager()->upsertPeer("picture-test", "Ana", "127.0.0.1", 1);
        auto *room = w->chatTabs()->mainRoom();
        const auto before = room->registry().size();
        QImage image(22, 18, QImage::Format_ARGB32);
        image.fill(Qt::green);
        for (bool accept : {false, true}) {
            bool shown = false;
            QTimer dialog;
            connect(&dialog, &QTimer::timeout, this, [&] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    shown = !box->iconPixmap().isNull();
                    box->button(accept ? QMessageBox::Ok : QMessageBox::Cancel)->click();
                }
            });
            dialog.start(10);
            emit room->attachmentsRequested({}, image);
            QTRY_VERIFY(shown);
            QCOMPARE(room->registry().size(), before + int(accept));
        }
        w->userManager()->removePeer("picture-test");
    }

    void quick_smileys_insert_at_cursor() {
        auto *room = w->chatTabs()->mainRoom();
        auto *picker = room->findChild<QToolButton *>("emojiPicker");
        QVERIFY(picker && picker->isVisible());
        auto *input = room->inputEdit();
        input->setPlainText("AB");
        input->moveCursor(QTextCursor::Right);
        QTimer::singleShot(0, room, [room] {
            auto *menu = room->findChild<QMenu *>();
            if (!menu) return;
            for (auto *button : menu->findChildren<QToolButton *>()) {
                if (button->isVisible() && button->toolTip() == "🙂") {
                    button->click();
                    return;
                }
            }
            menu->close();
        });
        picker->click();
        QCOMPARE(input->toPlainText(), QString("A🙂B"));
        input->clear();
    }

    void room_message_registry_and_smiley_resources() {
        ChatRoomWidget *r = w->chatTabs()->mainRoom();
        const QString id = r->appendMessage("Alen", "Pozdrav 🙂", true, false, QDateTime(), QString(), "me");
        QVERIFY(!id.isEmpty());
        QVERIFY(r->buildMessageHtml(id).contains("lwsmiley://smile"));
        QCOMPARE(r->registry().value(id).text, QString("Pozdrav 🙂"));   // sačuvan čist Unicode
        for (const QString &k : smileys::kinds()) {
            const QVariant v = r->historyView()->document()->resource(QTextDocument::ImageResource, QUrl("lwsmiley://" + k));
            QVERIFY2(v.isValid(), qPrintable(k));
        }
        QVERIFY(plain(r).contains("Alen"));
    }
    void room_reactions_single_per_user() {
        ChatRoomWidget *r = w->chatTabs()->mainRoom();
        const QString id = r->appendMessage("Alen", "reaguj", false, false, QDateTime(), QString(), "p1");
        QCOMPARE(r->toggleReaction(id, "👍", "u1"), QString("👍"));
        QCOMPARE(r->toggleReaction(id, "❤️", "u1"), QString("❤️"));   // zamena
        QCOMPARE(r->registry().value(id).reactions.size(), 1);
        QCOMPARE(r->toggleReaction(id, "❤️", "u1"), QString());       // skidanje
        QVERIFY(r->registry().value(id).reactions.isEmpty());
        QCOMPARE(r->toggleReaction("nepostoji", "👍", "u1"), QString());
    }
    void room_edit_delete_authority() {
        ChatRoomWidget *r = w->chatTabs()->mainRoom();
        const QString id = r->appendMessage("Pera", "original", false, false, QDateTime(), QString(), "pera");
        QVERIFY(!r->editMessage(id, "hak", "neko-drugi"));
        QVERIFY(r->editMessage(id, "izmenjeno", "pera"));
        QVERIFY(r->buildMessageHtml(id).contains("izmenjeno"));
        QVERIFY(r->buildMessageHtml(id).contains("(izmenjeno)"));
        QVERIFY(!r->deleteMessage(id, "neko-drugi"));
        QVERIFY(r->deleteMessage(id, "pera"));
        QVERIFY(r->buildMessageHtml(id).contains("obrisao"));
        QVERIFY(!r->editMessage(id, "opet", "pera"));
    }
    void room_pin_banner_and_scroll() {
        ChatRoomWidget *r = w->chatTabs()->addChannel("#pins");
        QVector<QString> ids;
        for (int i = 0; i < 5; ++i) ids << r->appendMessage("A", QString("poruka %1").arg(i), false, false, QDateTime(), QString(), "a");
        QVERIFY(!r->pinBannerVisible());
        for (int i = 0; i < 4; ++i) r->togglePin(ids[i], true);
        QVERIFY(r->pinBannerVisible());
        QCOMPARE(r->pinnedIds().size(), 4);
        QVERIFY(r->scrollToMessage(ids[2]));
        r->togglePin(ids[0], false);
        QCOMPARE(r->pinnedIds().size(), 3);
        for (int i = 1; i < 4; ++i) r->togglePin(ids[i], false);
        QVERIFY(!r->pinBannerVisible());
    }
    void room_find_bar() {
        ChatRoomWidget *r = w->chatTabs()->addChannel("#find");
        r->appendMessage("A", "jabuka i kruska", false, false, QDateTime(), QString(), "a");
        r->appendMessage("A", "druga jabuka", false, false, QDateTime(), QString(), "a");
        r->openFindBarWith("jabuka");
        QVERIFY(r->findBarVisible());
        QCOMPARE(r->findMatchCount(), 2);
        r->openFindBarWith("nema_ovoga");
        QCOMPARE(r->findMatchCount(), 0);
    }
    void room_submit_reply_quote_and_formatting() {
        ChatRoomWidget *r = w->chatTabs()->addChannel("#sub");
        QStringList sent;
        connect(r, &ChatRoomWidget::messageSubmitted, this, [&](const QString &t) { sent << t; });
        const QString id = r->appendMessage("Mika", "zdravo svima", false, false, QDateTime(), QString(), "mika");
        r->inputEdit()->setPlainText("odgovor :)");
        r->startReplyForTest(id);
        QVERIFY(r->replyBar()->isVisibleTo(r));
        r->submitForTest();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent[0], QString("> Mika: zdravo svima\nodgovor 🙂"));
        QVERIFY(!r->replyBar()->isVisibleTo(r));
        r->boldButton()->setChecked(true);
        r->inputEdit()->setPlainText("jako");
        r->submitForTest();
        QCOMPARE(sent.last(), QString("**jako**"));
        r->boldButton()->setChecked(false);
        r->inputEdit()->setPlainText("/help");
        r->submitForTest();
        QCOMPARE(sent.last(), QString("/help"));
        r->inputEdit()->setPlainText("   ");
        r->submitForTest();
        QCOMPARE(sent.size(), 3);
        QVERIFY(renderBodyWithQuotes("> Mika: zdravo svima\nodgovor").contains("Mika"));
    }
    void room_typing_indicator() {
        ChatRoomWidget *r = w->chatTabs()->mainRoom();
        r->showTypingIndicator("Pera");
        QVERIFY(r->typingText().contains("Pera"));
        r->appendMessage("Pera", "gotovo", false, false, QDateTime(), QString(), "pera");
        QVERIFY(r->typingText().isEmpty());
    }

    // ------------------------------------------------------------ MainWindow: mreža -> UI
    void window_peer_join_and_user_list() {
        w->userManager()->upsertPeer("peer-1", "Pera", "10.0.0.5", 53001, "pc-pera");
        QVERIFY(w->userList()->itemFor("peer-1"));
        QVERIFY(w->userList()->itemFor("peer-1")->text().contains("Pera"));
        QVERIFY(w->chatTabs()->mainRoom()->historyView()->toPlainText().contains("Pera se pridružio"));
        QVERIFY(w->userList()->selfItem()->text().contains("Tester"));
    }
    void window_receive_channel_message_and_mention_unread() {
        ChatRoomWidget *other = w->chatTabs()->addChannel("#mention");
        w->chatTabs()->setCurrentWidget(w->chatTabs()->mainRoom());
        emit w->network()->chatMessageReceived("#mention", "peer-1", "ej @tester dođi", "m-1");
        QVERIFY(plain(other).contains("ej @tester dođi"));
        const int idx = w->chatTabs()->indexOf(other);
        QVERIFY(w->chatTabs()->tabText(idx).startsWith("🔴"));
        w->chatTabs()->setCurrentWidget(other);
        QVERIFY(!w->chatTabs()->tabText(idx).startsWith("🔴"));
        // obična poruka u drugom tabu -> plavi marker
        w->chatTabs()->setCurrentWidget(w->chatTabs()->mainRoom());
        emit w->network()->chatMessageReceived("#mention", "peer-1", "obicno", "m-2");
        QVERIFY(w->chatTabs()->tabText(idx).startsWith("🔵"));
        // kanal se kreira na prvu poruku
        emit w->network()->chatMessageReceived("#novi", "peer-1", "zdravo", "m-3");
        QVERIFY(w->chatTabs()->getChannel("#novi"));
    }
    void window_action_message() {
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-1", "/me maše", "m-act");
        QVERIFY(plain(w->chatTabs()->mainRoom()).contains("* Pera maše"));
    }
    void window_private_message_opens_tab() {
        emit w->network()->privateMessageReceived("peer-1", "psst", "pm-1");
        ChatRoomWidget *pr = w->chatTabs()->getPrivateChat("peer-1");
        QVERIFY(pr);
        QVERIFY(plain(pr).contains("psst"));
        QVERIFY(w->chatTabs()->tabText(w->chatTabs()->indexOf(pr)).contains("💬"));
    }
    void window_remote_reaction_pin_edit_delete() {
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-1", "remote", "rm-1");
        ChatRoomWidget *r = w->chatTabs()->mainRoom();
        emit w->network()->reactionReceived("peer-1", MAIN_CHANNEL, "rm-1", "🎉");
        QCOMPARE(r->registry().value("rm-1").reactions.size(), 1);
        emit w->network()->pinReceived("peer-1", MAIN_CHANNEL, "rm-1", true);
        QVERIFY(r->registry().value("rm-1").pinned);
        emit w->network()->editReceived("peer-1", MAIN_CHANNEL, "rm-1", "remote2");
        QCOMPARE(r->registry().value("rm-1").text, QString("remote2"));
        emit w->network()->editReceived("peer-x", MAIN_CHANNEL, "rm-1", "tudje");   // tuđa izmena odbijena
        QCOMPARE(r->registry().value("rm-1").text, QString("remote2"));
        emit w->network()->typingReceived("peer-1", MAIN_CHANNEL);
        QVERIFY(r->typingText().contains("Pera"));
        emit w->network()->deleteReceived("peer-1", MAIN_CHANNEL, "rm-1");
        QVERIFY(r->registry().value("rm-1").deleted);
    }
    void window_ignore_and_block() {
        w->userManager()->upsertPeer("peer-2", "Mile", "10.0.0.6", 53001, "pc-mile");
        w->toggleIgnoreUser("peer-2");
        QVERIFY(w->isIgnored("peer-2"));
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-2", "ignorisan_tekst", "ig-1");
        QVERIFY(!plain(w->chatTabs()->mainRoom()).contains("ignorisan_tekst"));
        w->toggleIgnoreUser("peer-2");
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-2", "vidljiv_tekst", "ig-2");
        QVERIFY(plain(w->chatTabs()->mainRoom()).contains("vidljiv_tekst"));

        w->toggleBlockUser("peer-2");
        QVERIFY(w->isBlocked("peer-2"));
        QVERIFY(settings().blockedUsers().contains("peer-2"));
        QVERIFY(w->userList()->itemFor("peer-2")->text().contains("🚫"));
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-2", "blokiran_tekst", "bl-1");
        QVERIFY(!plain(w->chatTabs()->mainRoom()).contains("blokiran_tekst"));
        emit w->network()->privateMessageReceived("peer-2", "blokiran_pm", "bl-2");
        QVERIFY(!w->chatTabs()->getPrivateChat("peer-2"));
        // veliki fajl/slika od blokiranog: tiho odbijanje, nema pending
        w->unblockUser("peer-2");
        QVERIFY(!w->isBlocked("peer-2"));
        QVERIFY(!settings().blockedUsers().contains("peer-2"));
    }
    void window_auto_accept_size_limit() {
        QJsonObject info{{"transfer_id", "t-big"}, {"filename", "x.png"}, {"size", double(MAX_AUTO_ACCEPT_IMAGE_BYTES + 1)},
                         {"is_image", true}, {"message_id", "mm"}, {"channel", MAIN_CHANNEL}};
        emit w->network()->fileOfferReceived("peer-1", info);
        QVERIFY(w->lastStatusMessage().contains("prelazi limit"));
    }

    // ------------------------------------------------------------ slash komande
    void commands_help_unknown_nick_join_clear() {
        ChatRoomWidget *r = w->chatTabs()->mainRoom();
        QVERIFY(w->tryHandleCommand("/help", MAIN_CHANNEL));
        QVERIFY(plain(r).contains("Komande:"));
        QVERIFY(w->tryHandleCommand("/nepoznato", MAIN_CHANNEL));
        QVERIFY(plain(r).contains("Nepoznata komanda: /nepoznato"));
        QVERIFY(!w->tryHandleCommand("/me radi", MAIN_CHANNEL));   // /me nije komanda
        QVERIFY(!w->tryHandleCommand("obicno", MAIN_CHANNEL));
        QVERIFY(w->tryHandleCommand("/ping Nepostoji", MAIN_CHANNEL));
        QVERIFY(plain(r).contains("nije pronađen"));
        QVERIFY(w->tryHandleCommand("/join #komanda", MAIN_CHANNEL));
        QVERIFY(w->chatTabs()->getChannel("#komanda"));
        QCOMPARE(w->chatTabs()->currentWidget(), w->chatTabs()->getChannel("#komanda"));
        QVERIFY(w->tryHandleCommand("/ping per", MAIN_CHANNEL));      // prefiks nadimka
        QVERIFY(plain(r).contains("Ping poslat ka Pera"));
        QVERIFY(w->tryHandleCommand("/nick Novi", MAIN_CHANNEL));
        QCOMPARE(settings().nickname(), QString("Novi"));
        QVERIFY(w->windowTitle().contains("Novi"));
        QVERIFY(w->userList()->selfItem()->text().contains("Novi"));
        w->tryHandleCommand("/nick Tester", MAIN_CHANNEL);
        QVERIFY(w->tryHandleCommand("/clear", MAIN_CHANNEL));
        QVERIFY(plain(r).isEmpty());
    }
    void commands_msg_creates_private_chat() {
        QVERIFY(w->tryHandleCommand("/msg Mile zdravo Mile", MAIN_CHANNEL));
        ChatRoomWidget *pr = w->chatTabs()->getPrivateChat("peer-2");
        QVERIFY(pr);
        QVERIFY(plain(pr).contains("zdravo Mile"));
    }
    void submit_own_message_goes_to_history() {
        w->onChannelMessageSubmitted(MAIN_CHANNEL, "moja poruka");
        w->onChannelMessageSubmitted(MAIN_CHANNEL, "/me skace");
        const QJsonArray h = w->chatHistory()->channelMessages(MAIN_CHANNEL);
        QVERIFY(h.size() >= 2);
        QCOMPARE(h.last().toObject()["kind"].toString(), QString("action"));
        QCOMPARE(h.last().toObject()["text"].toString(), QString("skace"));
    }

    // ------------------------------------------------------------ izvoz
    void export_txt_html_plain_unicode() {
        w->chatHistory()->clearChannel(MAIN_CHANNEL);
        w->chatHistory()->appendChannelMessage(MAIN_CHANNEL, QJsonObject{{"author", "Alen"}, {"text", "Vidimo se 🙂 ❤️"},
            {"is_self", true}, {"kind", "message"}, {"timestamp", "2026-10-16T09:00:00"}});
        w->chatHistory()->appendChannelMessage(MAIN_CHANNEL, QJsonObject{{"author", "Pera"}, {"text", "<b>x</b>"},
            {"is_self", false}, {"kind", "message"}, {"timestamp", "2026-10-16T09:01:00"}});
        w->chatTabs()->setCurrentWidget(w->chatTabs()->mainRoom());
        const QString html = m_home.path() + "/exp.html", txt = m_home.path() + "/exp.txt";
        QVERIFY(w->exportCurrentChatTo(html, "html"));
        QVERIFY(w->exportCurrentChatTo(txt, "txt"));
        QFile fh(html); QVERIFY(fh.open(QIODevice::ReadOnly));
        const QString h = QString::fromUtf8(fh.readAll());
        QVERIFY(h.contains("🙂"));
        QVERIFY(!h.contains("lwsmiley://"));
        QVERIFY(h.contains("&lt;b&gt;x&lt;/b&gt;"));
        QFile ft(txt); QVERIFY(ft.open(QIODevice::ReadOnly));
        const QString t = QString::fromUtf8(ft.readAll());
        QVERIFY(t.contains("[2026-10-16 09:00:00] Alen: Vidimo se 🙂 ❤️"));
    }
    void global_search_dialog() {
        GlobalSearchDialog dlg(w->chatHistory());
        QString sc, key, txt;
        connect(&dlg, &GlobalSearchDialog::resultActivated, this, [&](const QString &a, const QString &b, const QString &c) { sc = a; key = b; txt = c; });
        dlg.input()->setText("Vidimo");
        QCOMPARE(dlg.results()->count(), 1);
        dlg.activateForTest(dlg.results()->item(0));
        QCOMPARE(sc, QString("channel"));
        QCOMPARE(key, QString(MAIN_CHANNEL));
        QVERIFY(txt.contains("Vidimo"));
    }

    // ------------------------------------------------------------ status / auto-away
    void status_change_and_auto_away() {
        const int away = w->statusCombo()->findData(STATUS_AWAY);
        w->statusCombo()->setCurrentIndex(away);
        QCOMPARE(w->network()->status, STATUS_AWAY);
        QVERIFY(w->userList()->selfItem()->text().contains(trStatus(STATUS_AWAY)));
        w->statusCombo()->setCurrentIndex(w->statusCombo()->findData(STATUS_ONLINE));
        w->markActivityForTest(120);
        w->checkIdle();
        QVERIFY(w->autoAwayActive());
        QCOMPARE(w->currentStatus(), STATUS_AWAY);
        QTest::keyClick(w->chatTabs()->mainRoom()->inputEdit(), Qt::Key_A);   // aktivnost vraća status
        QVERIFY(!w->autoAwayActive());
        QCOMPARE(w->currentStatus(), STATUS_ONLINE);
    }

    // ------------------------------------------------------------ tabla
    void message_board_post_sync_export() {
        QTemporaryDir d;
        MessageBoardWidget b(d.path() + "/b.json", "Alen");
        QList<QJsonObject> created;
        connect(&b, &MessageBoardWidget::postCreated, this, [&](const QJsonObject &o) { created << o; });
        b.inputEdit()->setPlainText("objava");
        b.postForTest();
        QCOMPARE(created.size(), 1);
        QCOMPARE(b.posts().size(), 1);
        QJsonArray incoming{created[0], QJsonObject{{"author", "Pera"}, {"text", "nova"}, {"timestamp", "2026-01-01T10:00:00"}}};
        b.syncPosts(incoming);
        QCOMPARE(b.posts().size(), 2);    // duplikat po (autor,timestamp) preskočen
        MessageBoardWidget b2(d.path() + "/b.json", "Alen");
        QCOMPARE(b2.posts().size(), 2);   // perzistentno
        QVERIFY(b2.exportHistory(d.path() + "/e.txt", "txt"));
        QVERIFY(b2.exportHistory(d.path() + "/e.html", "html"));
    }

    // ------------------------------------------------------------ podešavanja
    void settings_dialog_roundtrip() {
        ThemeManager tm;
        QVERIFY(tm.availableThemes().size() >= 11);
        SettingsHost host;
        host.hotkeyActive = [] { return false; };
        host.hotkeyError = [] { return QString("razlog"); };
        settings().setToggleHotkey("Ctrl+Alt+Z");
        SettingsDialog dlg(settings(), tm, host);
        dlg.nicknameEdit->setText("  Izmenjen ");
        dlg.themeCombo->setCurrentText("dark_nord");
        dlg.serverRadio->setChecked(true);
        dlg.serverHostEdit->setText("");
        dlg.serverPortSpin->setValue(54000);
        dlg.mentionCheck->setChecked(false);
        dlg.receiptsCheck->setChecked(false);
        dlg.volumeSlider->setValue(40);
        dlg.autoAwayMinutesSpin->setValue(7);
        dlg.hotkeyEdit->setKeySequence(QKeySequence("Ctrl+Alt+B"));
        dlg.applyToSettings();
        QCOMPARE(settings().nickname(), QString("Izmenjen"));
        QCOMPARE(settings().theme(), QString("dark_nord"));
        QVERIFY(!settings().readReceipts());
        QVERIFY(settings().useCentralServer());
        QCOMPARE(settings().serverHost(), QString("127.0.0.1"));
        QCOMPARE(settings().serverPort(), 54000);
        QVERIFY(!settings().notifyOnMention());
        QCOMPARE(int(settings().soundVolume() * 100), 40);
        QCOMPARE(settings().autoAwayMinutes(), 7);
        QCOMPARE(settings().toggleHotkey(), QString("Ctrl+Alt+B"));
        QVERIFY(dlg.hotkeyStatusLabel->text().contains("razlog"));
        // vrati da ostali testovi ne zavise
        settings().setUseCentralServer(false);
        settings().setNotifyOnMention(true);
        settings().setNickname("Tester");
        settings().setToggleHotkey("");
    }

    // ------------------------------------------------------------ nepoverljiv sadržaj
    void remote_content_is_not_trusted() {
        ChatRoomWidget r("bezbednost");
        r.appendMessage("Ana", "original", false, false, {}, "m1", "ana");
        r.toggleReaction("m1", "<a href=x>X</a>", "x");
        QVERIFY(!r.buildMessageHtml("m1").contains("<a href"));
        r.toggleReaction("m1", QString(40, 'a'), "y");
        QCOMPARE(r.registry().value("m1").reactions.size(), 1);
        QVERIFY(r.appendMessage("Eva", "krađa", false, false, {}, "m1", "eva").isEmpty());
        QVERIFY(r.editMessage("m1", "izmena", "ana"));
        const QString bad = "\"><a href=\"file:///x";
        const QString id = r.appendImageMessage("Eva", "", "", false, {}, bad, "eva");
        QVERIFY(!id.isEmpty() && id != bad);

        const auto before = w->chatHistory()->channelMessages(MAIN_CHANNEL).size();
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-1", "jednom", "dup-1");
        emit w->network()->chatMessageReceived(MAIN_CHANNEL, "peer-2", "opet", "dup-1");
        QCOMPARE(w->chatHistory()->channelMessages(MAIN_CHANNEL).size(), before + 1);

        MessageBoardWidget board(m_home.filePath("xss.json"), "x");
        board.addPost({{"author", "<script>1</script>"}, {"text", "<img src=x>"}, {"timestamp", "t"}});
        QVERIFY(board.exportHistory(m_home.filePath("xss.html"), "html"));
        QFile f(m_home.filePath("xss.html"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray html = f.readAll();
        QVERIFY(!html.contains("<script>") && !html.contains("<img"));
    }
    void changes_survive_restart() {
        emit w->network()->privateMessageReceived("peer-9", "prvo", "h-1");
        emit w->network()->privateMessageReceived("peer-9", "drugo", "h-2");
        emit w->network()->editReceived("peer-9", QString(), "h-1", "prvo izmenjeno");
        emit w->network()->reactionReceived("peer-9", QString(), "h-1", "👍");
        emit w->network()->pinReceived("peer-9", QString(), "h-1", true);
        auto *tabs = w->chatTabs();
        emit tabs->tabCloseRequested(tabs->indexOf(tabs->getPrivateChat("peer-9")));
        QVERIFY(!tabs->getPrivateChat("peer-9"));
        emit w->network()->deleteReceived("peer-9", QString(), "h-2");   // dok je razgovor zatvoren
        auto *room = w->getOrCreatePrivateRoom("peer-9", "Deveti");
        const auto first = room->registry().value("h-1");
        QCOMPARE(first.text, QString("prvo izmenjeno"));
        QVERIFY(first.edited && first.pinned);
        QCOMPARE(first.reactions.size(), 1);
        QVERIFY(room->registry().value("h-2").deleted);
        QVERIFY(!plain(room).contains("drugo"));
        emit w->network()->privateMessageReceived("peer-9", "prvo", "h-1");   // ponovljeno slanje
        QCOMPARE(room->registry().size(), 2);
    }
    void file_offers_wait_in_line() {
        const auto offer = [&](const QString &from, int i) {
            emit w->network()->fileOfferReceived(from, {{"transfer_id", QString("%1-%2").arg(from).arg(i)}, {"filename", "a.txt"}, {"size", 10}});
        };
        for (int i = 0; i < 8; ++i) offer("peer-1", i);
        offer("peer-2", 0);
        QCOMPARE(w->waitingOffers(), 6);   // najviše 5 po korisniku
        QVERIFY(w->offerBox() && !w->offerBox()->isModal());
        auto *first = w->offerBox();
        first->button(QMessageBox::No)->click();
        QTRY_VERIFY(w->offerBox() && w->waitingOffers() == 5);
        for (auto *b : w->offerBox()->buttons())
            if (b->text().contains("Odbij sve")) { b->click(); break; }
        QCOMPARE(w->waitingOffers(), 0);
        QVERIFY(!w->offerBox());
    }
    void verify_person_and_same_nickname() {
        const QString first(64, '1'), second(64, '2');
        UserInfoDialog dlg("Ana", {{"nickname", "Ana"}, {"verify_code", verificationCode(first, second)}, {"verified", false}});
        QSignalSpy changed(&dlg, &UserInfoDialog::verifiedChanged);
        auto *code = dlg.findChild<QLabel *>("verifyCode");
        QVERIFY(code);
        QCOMPARE(QString(code->text()).remove(QRegularExpression("\\s")).size(), 60);
        dlg.findChild<QCheckBox *>("verifyCheck")->click();
        QCOMPARE(changed.count(), 1);
        QVERIFY(changed[0][0].toBool());
        QVERIFY(!UserInfoDialog("Ja", {{"nickname", "Ja"}, {"is_self", true}}).findChild<QLabel *>("verifyCode"));

        auto *main = w->chatTabs()->mainRoom();
        w->userManager()->upsertPeer(first, "Zorica", "", 0);
        QVERIFY(!plain(main).contains("već koristi drugi uređaj"));
        w->userManager()->upsertPeer(second, "zorica", "", 0);
        QVERIFY(plain(main).contains("„zorica” već koristi drugi uređaj"));
        w->userManager()->removePeer(first);
        w->userManager()->removePeer(second);
    }
    void invite_fills_server_settings() {
        const QString id(64, 'a');
        ThemeManager themes;
        SettingsDialog dlg(settings(), themes, {}, nullptr);
        auto *tabs = dlg.findChild<QTabWidget *>();
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->widget(i)->isAncestorOf(dlg.inviteEdit)) tabs->setCurrentIndex(i);
        dlg.show();
        QVERIFY2(dlg.inviteEdit->height() >= dlg.inviteEdit->minimumSizeHint().height(), "polje za pozivnicu je zgnječeno");
        dlg.inviteEdit->setText("  lanwave://10.0.0.7:53999#" + id + ".tajna  ");
        dlg.applyToSettings();
        QCOMPARE(settings().serverHost(), QString("10.0.0.7"));
        QCOMPARE(settings().serverPort(), 53999);
        QCOMPARE(settings().serverId(), id);
        QCOMPARE(settings().serverInvite(), QString("tajna"));
        QVERIFY(settings().useCentralServer());
        QVERIFY(!settings().shareSystemInfo());
        settings().setUseCentralServer(false);
        settings().setServerKey({}, {});
    }
    void links_survive_markdown() {
        const QString star = processLine("https://a.rs/*x*/b **jako**");
        QVERIFY(star.contains("href=\"https://a.rs/*x*/b\""));
        QVERIFY(star.contains("<b>jako</b>"));
        const QString bold = processLine("**https://a.rs**");
        QVERIFY(bold.startsWith("<b><a href=\"https://a.rs\""));
        QVERIFY(bold.endsWith("</a></b>"));
    }
    void voice_link_selects_message() {
        ChatRoomWidget r("glas");
        QFile wav(m_home.filePath("v.wav"));
        QVERIFY(wav.open(QIODevice::WriteOnly));
        wav.write("RIFF");
        wav.close();
        const QString id = r.appendVoiceMessage("Ana", wav.fileName(), 1000, false, {}, "0123456789abcdef", "ana");
        QSignalSpy clicked(r.historyView(), &QTextBrowser::anchorClicked);
        QVERIFY(r.buildMessageHtml(id).contains("lwvoice:" + id));
        r.activateLinkForTest(QUrl("lwvoice:" + id));
        QVERIFY(r.buildMessageHtml(id).contains("/0:01") || r.currentVoiceId() == id);
    }
    void search_result_restores_closed_private_chat() {
        w->chatHistory()->appendPrivateMessage("stari", "Stari", {{"author", "Stari"}, {"text", "davna poruka"}});
        QVERIFY(!w->chatTabs()->getPrivateChat("stari"));
        QVERIFY(QMetaObject::invokeMethod(w, [this] { w->openSearchResult("private", "stari", "davna"); }));
        auto *room = w->chatTabs()->getPrivateChat("stari");
        QVERIFY(room);
        QCOMPARE(room->findMatchCount(), 1);
        QVERIFY(w->chatTabs()->tabText(w->chatTabs()->indexOf(room)).contains("Stari"));
    }
    void unread_badge_clears_on_return() {
        auto *tabs = w->chatTabs();
        tabs->setCurrentWidget(tabs->mainRoom());
        tabs->markUnread(tabs->mainRoom(), true);
        QVERIFY(tabs->tabText(0).startsWith("🔴"));
        QWidget other;
        other.show();
        other.activateWindow();
        QTRY_VERIFY(!w->isActiveWindow());
        w->activateWindow();
        QTRY_VERIFY(w->isActiveWindow());
        QTRY_VERIFY(!tabs->tabText(0).startsWith("🔴"));
    }

    // ------------------------------------------------------------ zip
    void zip_folder_is_readable() {
        QTemporaryDir d;
        QDir().mkpath(d.path() + "/src/sub");
        QFile a(d.path() + "/src/a.txt"); QVERIFY(a.open(QIODevice::WriteOnly)); a.write("hello"); a.close();
        QFile b(d.path() + "/src/sub/č ć.bin"); QVERIFY(b.open(QIODevice::WriteOnly)); b.write(QByteArray(300000, 'x')); b.close();
        QString err;
        QVERIFY2(zipFolder(d.path() + "/src", d.path() + "/out.zip", &err), qPrintable(err));
        QProcess py;
        py.start("python3", {"-c", "import zipfile,sys; z=zipfile.ZipFile(sys.argv[1]); assert z.testzip() is None; "
                                   "print(sorted(z.namelist())); print(z.read('a.txt').decode())", d.path() + "/out.zip"});
        QVERIFY(py.waitForFinished(15000));
        QCOMPARE(py.exitCode(), 0);
        const QString out = QString::fromUtf8(py.readAllStandardOutput());
        QVERIFY(out.contains("a.txt"));
        QVERIFY(out.contains("sub/č ć.bin"));
        QVERIFY(out.contains("hello"));
    }
};

QTEST_MAIN(TestUi)
#include "test_ui.moc"
