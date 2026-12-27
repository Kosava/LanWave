#include "Icons.h"
#include "../config/Constants.h"

#include <QBrush>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>

namespace bc {

QIcon statusDotIcon(const QString &status, int size) {
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QBrush(QColor(statusColor(status))));
    p.setPen(Qt::NoPen);
    p.drawEllipse(0, 0, size - 1, size - 1);
    p.end();
    return QIcon(pix);
}

QIcon avatarIcon(const QString &avatarB64, int size, std::optional<bool> windowActive,
                 const QString &name) {
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath circle;
    circle.addEllipse(QRectF(0, 0, size, size));
    p.setClipPath(circle);
    QPixmap src;
    if (!avatarB64.isEmpty() && src.loadFromData(QByteArray::fromBase64(avatarB64.toLatin1()))) {
        src = src.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawPixmap((size - src.width()) / 2, (size - src.height()) / 2, src);
    } else {
        static const QColor colors[] = {"#475ad5", "#037f79", "#9750ad", "#be542f"};
        p.fillRect(pix.rect(), colors[qHash(name, 0) % 4]);
        QFont font = p.font();
        font.setPixelSize(size / 2);
        font.setBold(true);
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(pix.rect(), Qt::AlignCenter, name.trimmed().left(1).toUpper());
    }
    p.setClipping(false);
    if (windowActive.has_value()) {
        const int badge = qMax(8, size / 3);
        QColor c(FOCUS_ACTIVE_COLOR);
        if (!*windowActive) c.setAlphaF(0.30);
        p.setBrush(QBrush(c));
        p.setPen(QPen(QColor(255, 255, 255, 220), 1));
        p.drawEllipse(size - badge, size - badge, badge, badge);
    }
    p.end();
    return QIcon(pix);
}

} // namespace bc
