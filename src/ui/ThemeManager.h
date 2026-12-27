// Učitavanje i primena QSS tema (ugrađene u resurse: :/themes/*.qss).
#pragma once
#include <QString>
#include <QStringList>

namespace bc {
class ThemeManager {
public:
    QStringList availableThemes() const;
    bool applyTheme(const QString &name) const;
};
} // namespace bc
