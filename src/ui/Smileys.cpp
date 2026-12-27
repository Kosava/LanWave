#include "Smileys.h"

#include <QBrush>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>
#include <QScreen>
#include <cmath>
#include <utility>

namespace bc {
namespace smileys {

namespace {

constexpr double CANVAS = 64;

const QColor kFaceHighlight("#FFF3B0");
const QColor kFaceYellow("#FFD21E");
const QColor kFaceYellowDark("#E6A400");
const QColor kFaceOutline("#C98A00");
const QColor kBlack("#2b2b2b");
const QColor kWhite("#FFFFFF");
const QColor kRed("#E0394B");
const QColor kPink("#E8809C");
const QColor kTearBlue("#6FB7E8");
const QColor kLens("#263544");

const QList<std::pair<QString, QColor>> &heartColors() {
    static const QList<std::pair<QString, QColor>> v = {
        {"heart_orange", QColor("#FF8C42")}, {"heart_yellow", QColor("#FFD93D")},
        {"heart_green", QColor("#4CAF7D")},  {"heart_blue", QColor("#4A90D9")},
        {"heart_purple", QColor("#9B6FD1")}, {"heart_black", QColor("#3A3A3A")},
        {"heart_white", QColor("#F2F2F2")},
    };
    return v;
}

QPen pen(const QColor &c, double w, Qt::PenCapStyle cap = Qt::SquareCap) {
    return QPen(QBrush(c), w, Qt::SolidLine, cap, Qt::BevelJoin);
}

void drawFace(QPainter &p) {
    const QRectF rect(4, 4, CANVAS - 8, CANVAS - 8);
    QRadialGradient g(QPointF(CANVAS * 0.38, CANVAS * 0.34), CANVAS * 0.62);
    g.setColorAt(0.0, kFaceHighlight);
    g.setColorAt(0.55, kFaceYellow);
    g.setColorAt(1.0, kFaceYellowDark);
    p.setBrush(QBrush(g));
    p.setPen(pen(kFaceOutline, 2.6));
    p.drawEllipse(rect);
    // staklasti odsjaj u gornjem levom delu
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(QColor(255, 255, 255, 110)));
    p.translate(CANVAS * 0.33, CANVAS * 0.26);
    p.rotate(-28);
    p.drawEllipse(QPointF(0, 0), CANVAS * 0.16, CANVAS * 0.085);
    p.restore();
}

void eyebrow(QPainter &p, double cx, double cy, double angle, double width = 11.0, double thickness = 2.6) {
    p.save();
    p.translate(cx, cy);
    p.rotate(angle);
    p.setPen(pen(kBlack, thickness, Qt::RoundCap));
    p.drawLine(QPointF(-width / 2, 0), QPointF(width / 2, 0));
    p.restore();
}

void sweatDrop(QPainter &p, double cx, double cy, double scale = 1.0) {
    QPainterPath path;
    const double s = 7 * scale;
    path.moveTo(cx, cy - s);
    path.quadTo(cx + s * 0.85, cy + s * 0.7, cx, cy + s * 1.3);
    path.quadTo(cx - s * 0.85, cy + s * 0.7, cx, cy - s);
    p.setPen(pen(kTearBlue.darker(115), 1.2));
    p.setBrush(QBrush(kTearBlue));
    p.drawPath(path);
}

void sleepZzz(QPainter &p) {
    p.save();
    QFont font = p.font();
    font.setBold(true);
    const double spec[3][3] = {{0, 0, 11}, {7, -9, 9}, {13, -17, 7}};
    for (const auto &s : spec) {
        font.setPointSizeF(s[2]);
        p.setFont(font);
        p.setPen(pen(kFaceOutline.darker(140), 1));
        p.drawText(QPointF(CANVAS * 0.66 + s[0], CANVAS * 0.30 + s[1]), "Z");
    }
    p.restore();
}

void miniHeart(QPainter &p, double cx, double cy, double s, const QColor *color = nullptr) {
    const QColor c = color ? *color : kRed;
    QPainterPath path;
    path.moveTo(cx, cy + s * 0.75);
    path.cubicTo(cx - s * 1.25, cy - s * 0.5, cx - s * 0.55, cy - s * 1.35, cx, cy - s * 0.35);
    path.cubicTo(cx + s * 0.55, cy - s * 1.35, cx + s * 1.25, cy - s * 0.5, cx, cy + s * 0.75);
    p.setPen(pen(c.darker(130), 1.2));
    p.setBrush(QBrush(c));
    p.drawPath(path);
}

void burstRays(QPainter &p) {
    p.save();
    p.setPen(pen(kFaceOutline.darker(130), 2.2, Qt::RoundCap));
    const double cx = CANVAS / 2, cy = CANVAS / 2, r1 = CANVAS * 0.46, r2 = CANVAS * 0.58;
    for (int deg : {-35, -15, 15, 35, 160, 180, 200}) {
        const double rad = (deg - 90) * M_PI / 180.0;
        p.drawLine(QPointF(cx + r1 * std::cos(rad), cy + r1 * std::sin(rad)),
                   QPointF(cx + r2 * std::cos(rad), cy + r2 * std::sin(rad)));
    }
    p.restore();
}

void partyHat(QPainter &p) {
    p.save();
    const double cx = CANVAS * 0.56;
    QPainterPath path;
    path.moveTo(cx - 11, CANVAS * 0.18);
    path.lineTo(cx + 11, CANVAS * 0.18);
    path.lineTo(cx, CANVAS * -0.08);
    path.closeSubpath();
    p.setPen(pen(kPink.darker(130), 1.4));
    p.setBrush(QBrush(kPink));
    p.drawPath(path);
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(QColor("#FFD93D")));
    p.drawEllipse(QPointF(cx, CANVAS * -0.08), 3.4, 3.4);
    struct Dot { double dx, dy; const char *col; };
    for (const Dot &d : {Dot{-18, -4, "#4A90D9"}, Dot{16, -2, "#4CAF7D"}, Dot{-8, -14, "#FFD93D"}}) {
        p.setBrush(QBrush(QColor(d.col)));
        p.drawEllipse(QPointF(cx + d.dx, CANVAS * 0.16 + d.dy), 2.0, 2.0);
    }
    p.restore();
}

void eye(QPainter &p, double cx, double cy, double r = 4.2, bool closed = false) {
    if (closed) {
        p.setPen(pen(kBlack, 2.6, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(cx - r, cy - r * 0.5, r * 2, r * 1.6), 200 * 16, 140 * 16);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(QBrush(kBlack));
        p.drawEllipse(QRectF(cx - r * 0.5, cy - r * 0.5, r, r));
    }
}

void mouthCurve(QPainter &p, double y, double width, double bulge, bool smiling, double thickness = 3.2) {
    QPainterPath path;
    const double cx = CANVAS / 2;
    const double x0 = cx - width / 2, x1 = cx + width / 2;
    const double ctrlY = smiling ? y + bulge : y - bulge;
    path.moveTo(x0, y);
    path.quadTo(cx, ctrlY, x1, y);
    p.setPen(pen(kBlack, thickness, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

void openMouth(QPainter &p, bool wide = false) {
    const double cx = CANVAS / 2, cy = CANVAS * 0.60;
    const double w = CANVAS * (wide ? 0.34 : 0.28);
    const double h = CANVAS * (wide ? 0.22 : 0.16);
    p.setPen(pen(kBlack, 2.4));
    p.setBrush(QBrush(kWhite));
    p.drawChord(QRectF(cx - w / 2, cy - h / 2, w, h), 0, -180 * 16);
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(kPink));
    p.drawChord(QRectF(cx - w * 0.32, cy, w * 0.64, h * 0.42), 0, -180 * 16);
}

void oMouth(QPainter &p) {
    const double cx = CANVAS / 2, cy = CANVAS * 0.62, r = CANVAS * 0.10;
    p.setPen(pen(kBlack, 2.4));
    p.setBrush(QBrush(kWhite));
    p.drawEllipse(QPointF(cx, cy), r, r * 1.15);
}

void tongue(QPainter &p) {
    const double cx = CANVAS / 2, cy = CANVAS * 0.66;
    QPainterPath path;
    path.moveTo(cx - 6, cy);
    path.quadTo(cx, cy + 12, cx + 6, cy);
    path.closeSubpath();
    p.setPen(pen(kFaceOutline.darker(110), 1.4));
    p.setBrush(QBrush(kPink));
    p.drawPath(path);
}

void tear(QPainter &p) {
    const double cx = CANVAS * 0.70, cy = CANVAS * 0.46;
    QPainterPath path;
    path.moveTo(cx, cy - 7);
    path.quadTo(cx + 6, cy + 5, cx, cy + 10);
    path.quadTo(cx - 6, cy + 5, cx, cy - 7);
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(kTearBlue));
    p.drawPath(path);
}

void mirroredTear(QPainter &p) {
    p.save();
    p.translate(CANVAS, 0);
    p.scale(-1, 1);
    tear(p);
    p.restore();
}

void sunglasses(QPainter &p, double lx, double rx, double y) {
    const double lw = CANVAS * 0.20, lh = CANVAS * 0.145;
    p.setPen(pen(kBlack, 2.2));
    p.setBrush(QBrush(kLens));
    p.drawRoundedRect(QRectF(lx - lw / 2, y - lh / 2, lw, lh), 4, 4);
    p.drawRoundedRect(QRectF(rx - lw / 2, y - lh / 2, lw, lh), 4, 4);
    p.drawLine(QPointF(lx + lw / 2, y), QPointF(rx - lw / 2, y));
}

void kissMouth(QPainter &p) {
    const double cx = CANVAS / 2, cy = CANVAS * 0.62;
    p.setPen(pen(kFaceOutline.darker(110), 1.2));
    p.setBrush(QBrush(kPink));
    p.drawEllipse(QPointF(cx, cy), 5.5, 6.5);
    QPainterPath h;
    const double hx = CANVAS * 0.76, hy = CANVAS * 0.22, s = 5.0;
    h.moveTo(hx, hy + s * 0.6);
    h.cubicTo(hx - s, hy - s * 0.4, hx - s * 0.5, hy - s * 1.2, hx, hy - s * 0.3);
    h.cubicTo(hx + s * 0.5, hy - s * 1.2, hx + s, hy - s * 0.4, hx, hy + s * 0.6);
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(kRed));
    p.drawPath(h);
}

void wavyMouth(QPainter &p) {
    const double cx = CANVAS / 2, y = CANVAS * 0.60;
    QPainterPath path;
    path.moveTo(cx - 12, y);
    path.quadTo(cx - 6, y - 5, cx, y);
    path.quadTo(cx + 6, y + 5, cx + 12, y);
    p.setPen(pen(kBlack, 3.0, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

void heart(QPainter &p, const QColor *color = nullptr) {
    const QColor base = color ? *color : kRed;
    const double cx = CANVAS / 2, cy = CANVAS * 0.42, s = CANVAS * 0.34;
    QPainterPath path;
    path.moveTo(cx, cy + s * 0.75);
    path.cubicTo(cx - s * 1.25, cy - s * 0.5, cx - s * 0.55, cy - s * 1.35, cx, cy - s * 0.35);
    path.cubicTo(cx + s * 0.55, cy - s * 1.35, cx + s * 1.25, cy - s * 0.5, cx, cy + s * 0.75);
    QRadialGradient g(QPointF(cx - s * 0.2, cy - s * 0.3), s * 1.6);
    g.setColorAt(0.0, base.lighter(130));
    g.setColorAt(1.0, base);
    p.setPen(pen(base.darker(140), 1.6));
    p.setBrush(QBrush(g));
    p.drawPath(path);
}

} // namespace

const QStringList &kinds() {
    static const QStringList k = [] {
        QStringList l = {"smile", "grin", "sad", "wink", "tongue", "surprised", "heart", "laugh", "neutral",
                         "cool", "kiss", "unsure", "laugh_cry", "sweat", "heart_eyes", "thinking", "crying",
                         "angry", "shocked", "mind_blown", "party", "pleading", "sleepy", "zany"};
        for (const auto &h : heartColors()) l << h.first;
        return l;
    }();
    return k;
}

QPixmap renderBase(const QString &kind) {
    QPixmap pix(static_cast<int>(CANVAS), static_cast<int>(CANVAS));
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);

    if (kind == "heart") {
        heart(p);
        p.end();
        return pix;
    }
    for (const auto &h : heartColors()) {
        if (kind == h.first) {
            heart(p, &h.second);
            p.end();
            return pix;
        }
    }

    drawFace(p);
    const double eyeY = CANVAS * 0.40, lx = CANVAS * 0.37, rx = CANVAS * 0.63;

    if (kind == "smile") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        mouthCurve(p, CANVAS * 0.58, CANVAS * 0.42, CANVAS * 0.16, true);
    } else if (kind == "grin") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        openMouth(p);
    } else if (kind == "laugh") {
        eye(p, lx, eyeY, 4.2, true); eye(p, rx, eyeY, 4.2, true);
        openMouth(p, true);
    } else if (kind == "sad") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        mouthCurve(p, CANVAS * 0.62, CANVAS * 0.40, CANVAS * 0.14, false);
        tear(p);
    } else if (kind == "wink") {
        eye(p, lx, eyeY); eye(p, rx, eyeY, 4.2, true);
        mouthCurve(p, CANVAS * 0.58, CANVAS * 0.40, CANVAS * 0.15, true);
    } else if (kind == "tongue") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        openMouth(p);
        tongue(p);
    } else if (kind == "surprised") {
        eye(p, lx, eyeY, 4.6); eye(p, rx, eyeY, 4.6);
        oMouth(p);
    } else if (kind == "neutral") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        p.setPen(pen(kBlack, 3, Qt::RoundCap));
        p.drawLine(QPointF(CANVAS * 0.38, CANVAS * 0.60), QPointF(CANVAS * 0.62, CANVAS * 0.60));
    } else if (kind == "cool") {
        sunglasses(p, lx, rx, eyeY);
        mouthCurve(p, CANVAS * 0.60, CANVAS * 0.36, CANVAS * 0.10, true);
    } else if (kind == "kiss") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        kissMouth(p);
    } else if (kind == "unsure") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        wavyMouth(p);
    } else if (kind == "laugh_cry") {
        eye(p, lx, eyeY, 4.2, true); eye(p, rx, eyeY, 4.2, true);
        openMouth(p, true);
        tear(p); mirroredTear(p);
    } else if (kind == "sweat") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        mouthCurve(p, CANVAS * 0.58, CANVAS * 0.40, CANVAS * 0.13, true);
        sweatDrop(p, CANVAS * 0.76, CANVAS * 0.30);
    } else if (kind == "heart_eyes") {
        miniHeart(p, lx, eyeY, 5.0); miniHeart(p, rx, eyeY, 5.0);
        mouthCurve(p, CANVAS * 0.60, CANVAS * 0.38, CANVAS * 0.14, true);
    } else if (kind == "thinking") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        eyebrow(p, rx, eyeY - 8, -15);
        wavyMouth(p);
    } else if (kind == "crying") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        eyebrow(p, lx, eyeY - 8, 18, 9); eyebrow(p, rx, eyeY - 8, -18, 9);
        openMouth(p, true);
        tear(p); mirroredTear(p);
    } else if (kind == "angry") {
        eye(p, lx, eyeY); eye(p, rx, eyeY);
        eyebrow(p, lx, eyeY - 9, -22, 13); eyebrow(p, rx, eyeY - 9, 22, 13);
        mouthCurve(p, CANVAS * 0.62, CANVAS * 0.38, CANVAS * 0.11, false);
    } else if (kind == "shocked") {
        eye(p, lx, eyeY, 5.4); eye(p, rx, eyeY, 5.4);
        eyebrow(p, lx, eyeY - 11, -10, 9); eyebrow(p, rx, eyeY - 11, 10, 9);
        oMouth(p);
    } else if (kind == "mind_blown") {
        eye(p, lx, eyeY, 5.4); eye(p, rx, eyeY, 5.4);
        oMouth(p);
        burstRays(p);
    } else if (kind == "party") {
        eye(p, lx, eyeY, 4.2, true); eye(p, rx, eyeY, 4.2, true);
        mouthCurve(p, CANVAS * 0.58, CANVAS * 0.42, CANVAS * 0.16, true);
        partyHat(p);
    } else if (kind == "pleading") {
        eye(p, lx, eyeY, 5.8); eye(p, rx, eyeY, 5.8);
        eyebrow(p, lx, eyeY - 10, 12, 9); eyebrow(p, rx, eyeY - 10, -12, 9);
        p.setPen(pen(kBlack, 2.4, Qt::RoundCap));
        p.drawArc(QRectF(CANVAS * 0.44, CANVAS * 0.57, CANVAS * 0.12, CANVAS * 0.08), 200 * 16, 140 * 16);
    } else if (kind == "sleepy") {
        eye(p, lx, eyeY, 4.2, true); eye(p, rx, eyeY, 4.2, true);
        p.setPen(pen(kBlack, 2.6, Qt::RoundCap));
        p.drawLine(QPointF(CANVAS * 0.44, CANVAS * 0.60), QPointF(CANVAS * 0.56, CANVAS * 0.60));
        sleepZzz(p);
    } else if (kind == "zany") {
        eye(p, lx, eyeY, 5.0); eye(p, rx, eyeY, 4.2, true);
        openMouth(p);
        tongue(p);
    }
    p.end();
    return pix;
}

QPixmap pixmap(const QString &kind, int size) {
    static QHash<QPair<QString, int>, QPixmap> cache;
    const auto key = qMakePair(kind, size);
    auto it = cache.constFind(key);
    if (it != cache.constEnd()) return it.value();

    qreal dpr = 1.0;
    if (QGuiApplication::primaryScreen()) dpr = QGuiApplication::primaryScreen()->devicePixelRatio();
    if (dpr < 1.0) dpr = 1.0;
    const int px = qMax(1, int(size * dpr + 0.5));
    QPixmap base = renderBase(kind);
    QPixmap out = base.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    out.setDevicePixelRatio(dpr);
    cache.insert(key, out);
    return out;
}

} // namespace smileys
} // namespace bc
