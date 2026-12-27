#include "ThemeManager.h"
#include "../core/Resources.h"

#include <QApplication>
#include <QDir>
#include <QFile>

namespace bc {

QStringList ThemeManager::availableThemes() const {
    ensureResources();
    QStringList out;
    for (const QString &f : QDir(":/themes").entryList({"*.qss"}, QDir::Files))
        out << f.left(f.size() - 4);
    out.sort();
    return out;
}

bool ThemeManager::applyTheme(const QString &name) const {
    ensureResources();
    QFile f(QStringLiteral(":/themes/%1.qss").arg(name));
    if (!f.open(QIODevice::ReadOnly)) return false;
    qApp->setStyleSheet(QString::fromUtf8(f.readAll()));
    return true;
}

} // namespace bc
