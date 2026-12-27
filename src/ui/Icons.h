// Zajedničke ikonice: statusna tačkica i avatar (sa "aktivan prozor" bedžom).
#pragma once
#include <QIcon>
#include <QString>
#include <optional>

namespace bc {
inline const QString FOCUS_ACTIVE_COLOR = QStringLiteral("#43A047");
QIcon statusDotIcon(const QString &status, int size = 12);
QIcon avatarIcon(const QString &avatarB64, int size = 28, std::optional<bool> windowActive = std::nullopt, const QString &name = {});
} // namespace bc
