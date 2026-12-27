#include "UserInfoDialog.h"
#include "Icons.h"
#include "../core/I18n.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace bc {

static QLabel *plainValue(const QString &text) {
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setWordWrap(true);
    return label;
}

QString UserInfoDialog::val(const QVariantMap &info, const QString &key, const QString &def) {
    const QVariant v = info.value(key);
    if (!v.isValid() || v.isNull() || v.toString().isEmpty()) return def;
    return v.toString();
}

UserInfoDialog::UserInfoDialog(const QString &displayName, const QVariantMap &info, QWidget *parent)
    : QDialog(parent) {
    setWindowTitle(displayName);
    resize(500, 540);
    setMinimumWidth(380);
    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget;
    layout->addWidget(tabs, 1);
    tabs->addTab(buildProfileTab(info), "Profil");
    tabs->addTab(buildSystemTab(info), "Sistemske informacije");
    if (info.contains("verify_code")) tabs->addTab(buildVerifyTab(info), "Provera osobe");
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    auto *ok = new QPushButton("OK");
    ok->setObjectName("profileClose");
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    row->addWidget(ok);
    layout->addLayout(row);
}

QWidget *UserInfoDialog::buildVerifyTab(const QVariantMap &info) {
    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);
    auto *intro = new QLabel("Uporedi ovaj kod sa korisnikom, uživo ili telefonom. Ako je kod isti na oba uređaja, "
                             "sigurno razgovaraš sa tim uređajem.");
    intro->setWordWrap(true);
    layout->addWidget(intro);
    const QStringList groups = info.value("verify_code").toString().split(' ');
    QStringList lines;
    for (int i = 0; i < groups.size(); i += 4) lines << groups.mid(i, 4).join("  ");
    auto *code = plainValue(lines.join('\n'));
    code->setObjectName("verifyCode");
    code->setAlignment(Qt::AlignCenter);
    code->setStyleSheet("font-family: monospace; font-size: 18pt;");   // tema inače pregazi QFont
    layout->addWidget(code, 1);
    auto *check = new QCheckBox("Kod je isti. Označi kao provereno.");
    check->setObjectName("verifyCheck");
    check->setChecked(info.value("verified").toBool());
    connect(check, &QCheckBox::toggled, this, &UserInfoDialog::verifiedChanged);
    layout->addWidget(check);
    return w;
}

QWidget *UserInfoDialog::buildSystemTab(const QVariantMap &info) {
    auto *w = new QWidget;
    auto *form = new QFormLayout(w);
    form->addRow("Nadimak:", plainValue(val(info, "nickname")));
    form->addRow("Računar (hostname):", plainValue(val(info, "hostname")));
    form->addRow("Logon Name:", plainValue(val(info, "logon_name")));
    form->addRow("IP adresa:", plainValue(val(info, "ip")));
    form->addRow("Port:", plainValue(val(info, "port")));

    const QString status = info.value("status").toString();
    form->addRow("Status:", plainValue(status.isEmpty() ? QStringLiteral("—") : trStatus(status)));

    const QVariant lat = info.value("latency_ms");
    form->addRow("Poslednji ping:",
                 new QLabel(lat.isValid() && !lat.isNull() && lat.toInt() > 0 ? QStringLiteral("%1 ms").arg(lat.toInt())
                                                                              : QStringLiteral("—")));

    const QVariant wa = info.value("window_active");
    QString focus = "—";
    if (wa.isValid() && !wa.isNull()) focus = wa.toBool() ? "Da (gleda u chat)" : "Ne (prozor u pozadini)";
    form->addRow("Aktivan prozor:", new QLabel(focus));

    form->addRow(new QLabel("<b>Sistem</b>"));
    form->addRow("Operativni sistem:", plainValue(val(info, "os_info")));
    form->addRow("Procesor:", plainValue(val(info, "cpu_info")));
    const int ram = info.value("ram_mb").toInt();
    form->addRow("Memorija:", new QLabel(ram > 0 ? QStringLiteral("%1 MB").arg(ram) : QStringLiteral("—")));
    form->addRow("LanWave verzija:", plainValue(val(info, "app_version")));

    if (!info.value("is_self").toBool()) {
        form->addRow("Ignorisan:", new QLabel(info.value("ignored").toBool() ? "Da" : "Ne"));
        form->addRow("Blokiran:", new QLabel(info.value("blocked").toBool() ? "Da" : "Ne"));
    }
    return w;
}

QWidget *UserInfoDialog::buildProfileTab(const QVariantMap &info) {
    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);
    layout->addStretch(1);
    const QString nick = val(info, "nickname");
    auto *avatar = new QLabel;
    avatar->setPixmap(avatarIcon(info.value("avatar_b64").toString(), 94, std::nullopt, nick).pixmap(94, 94));
    layout->addWidget(avatar, 0, Qt::AlignHCenter);
    auto *name = plainValue(nick);
    name->setObjectName("profileName");
    name->setAlignment(Qt::AlignCenter);
    layout->addWidget(name);

    auto *statusRow = new QHBoxLayout;
    const QString status = info.value("status").toString();
    auto *dot = new QLabel;
    dot->setPixmap(statusDotIcon(status).pixmap(12, 12));
    auto *state = plainValue(status.isEmpty() ? QStringLiteral("—") : trStatus(status));
    state->setObjectName("profileStatus");
    statusRow->addStretch();
    statusRow->addWidget(dot);
    statusRow->addWidget(state);
    statusRow->addStretch();
    layout->addLayout(statusRow);
    layout->addSpacing(18);

    auto *details = new QFrame;
    details->setObjectName("profileDetails");
    auto *form = new QFormLayout(details);
    form->setContentsMargins(20, 16, 20, 16);
    form->setVerticalSpacing(12);
    auto addDetail = [form](const QString &title, const QString &value) {
        auto *label = plainValue(value);
        label->setProperty("detailValue", true);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        form->addRow(title, label);
    };
    addDetail("Računar", val(info, "hostname"));
    addDetail("IP adresa", val(info, "ip"));
    if (!info.value("is_self").toBool()) {
        const int ping = info.value("latency_ms", -1).toInt();
        addDetail("Poslednji ping", ping >= 0 ? QStringLiteral("%1 ms").arg(ping) : QStringLiteral("—"));
    }
    layout->setContentsMargins(28, 18, 28, 18);
    layout->addWidget(details);
    layout->addStretch(1);
    return w;
}

} // namespace bc
