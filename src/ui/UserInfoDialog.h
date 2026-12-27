// "Korisnički info" dijalog (Sistemske informacije / Profil).
#pragma once
#include <QDialog>
#include <QVariantMap>

namespace bc {
class UserInfoDialog : public QDialog {
    Q_OBJECT
public:
    UserInfoDialog(const QString &displayName, const QVariantMap &info, QWidget *parent = nullptr);
signals:
    void verifiedChanged(bool verified);
private:
    QWidget *buildVerifyTab(const QVariantMap &info);
    static QString val(const QVariantMap &info, const QString &key, const QString &def = QStringLiteral("—"));
    QWidget *buildSystemTab(const QVariantMap &info);
    QWidget *buildProfileTab(const QVariantMap &info);
};
} // namespace bc
