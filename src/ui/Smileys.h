// Programski nacrtani klasični "žuti" smajliji (originalna grafika, bez tuđih bitmapa).
#pragma once
#include <QPixmap>
#include <QString>
#include <QStringList>

namespace bc {
namespace smileys {

constexpr int ICON_SIZE = 26;     // inline veličina u istoriji chata (px)

const QStringList &kinds();
QPixmap pixmap(const QString &kind, int size = 20);   // keširano, HiDPI-svesno
QPixmap renderBase(const QString &kind);              // 64x64 originalno platno (bez keša)

} // namespace smileys
} // namespace bc
