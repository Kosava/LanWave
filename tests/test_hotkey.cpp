#include <QtTest>
#include "core/GlobalHotkey.h"

using namespace bc;

class TestHotkey : public QObject {
    Q_OBJECT
private slots:
    void parse_valid() {
        HotkeySpec s;
        QVERIFY(parseQtHotkey("Ctrl+Shift+B", &s));
        QCOMPARE(s.qtKey, int(Qt::Key_B));
        QVERIFY(s.mods.testFlag(Qt::ControlModifier));
        QVERIFY(s.mods.testFlag(Qt::ShiftModifier));
        QVERIFY(!s.mods.testFlag(Qt::AltModifier));
        QVERIFY(parseQtHotkey("Alt+F4", &s));
        QCOMPARE(s.qtKey, int(Qt::Key_F4));
        QVERIFY(parseQtHotkey("Meta+Space", &s));
        QVERIFY(parseQtHotkey("Ctrl+Alt+Delete", &s));
        QVERIFY(parseQtHotkey("ctrl+shift+b", &s));
        QVERIFY(parseQtHotkey("Ctrl+9", &s));
        QVERIFY(parseQtHotkey("F12", &s));
    }
    void parse_invalid() {
        QString err;
        QVERIFY(!parseQtHotkey("", nullptr, &err));
        QVERIFY(!err.isEmpty());
        QVERIFY(!isValidQtHotkey("   "));
        QVERIFY(!isValidQtHotkey("Ctrl+Shift"));
        QVERIFY(!isValidQtHotkey("Ctrl"));
        QVERIFY(!isValidQtHotkey("Ctrl+Banana"));
        QVERIFY(!isValidQtHotkey("blabla"));
        QVERIFY(!isValidQtHotkey("Ctrl+;"));    // nepodržan taster
    }
    void start_rejects_invalid_and_reports_reason() {
        GlobalHotkey hk;
        QVERIFY(!hk.start("Ctrl+Shift"));
        QVERIFY(!hk.isActive());
        QVERIFY(!hk.lastError().isEmpty());
        QVERIFY(!hk.start(""));
        QVERIFY(!hk.lastError().isEmpty());
    }
};

QTEST_MAIN(TestHotkey)
#include "test_hotkey.moc"
