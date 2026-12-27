#include "CustomTitleBar.h"
#include "../core/I18n.h"

#include <QHBoxLayout>
#include <QMouseEvent>

namespace bc {

CustomTitleBar::CustomTitleBar(QWidget *window, const QString &title, QWidget *parent)
    : QWidget(parent), m_win(window) {
    setObjectName("titleBar");
    setFixedHeight(34);
    setAttribute(Qt::WA_StyledBackground, true);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 0, 0);
    layout->setSpacing(6);

    auto *icon = new QLabel;
    icon->setPixmap(QIcon(":/icons/lanwave.svg").pixmap(24, 24));
    icon->setObjectName("titleIcon");
    layout->addWidget(icon);

    m_title = new QLabel(title);
    m_title->setObjectName("titleLabel");
    layout->addWidget(m_title);
    layout->addStretch(1);

    auto *minBtn = new QToolButton;
    minBtn->setObjectName("btnMinimize");
    minBtn->setText("─");
    minBtn->setToolTip(bc::tr("titlebar.minimize"));
    connect(minBtn, &QToolButton::clicked, m_win, &QWidget::showMinimized);

    m_max = new QToolButton;
    m_max->setObjectName("btnMaximize");
    m_max->setText("□");
    m_max->setToolTip(bc::tr("titlebar.maximize"));
    connect(m_max, &QToolButton::clicked, this, &CustomTitleBar::toggleMaximize);

    auto *closeBtn = new QToolButton;
    closeBtn->setObjectName("btnClose");
    closeBtn->setText("✕");
    closeBtn->setToolTip(bc::tr("titlebar.close"));
    connect(closeBtn, &QToolButton::clicked, m_win, &QWidget::close);

    for (QToolButton *b : {minBtn, m_max, closeBtn}) {
        b->setFixedSize(42, 34);
        b->setCursor(Qt::ArrowCursor);
        layout->addWidget(b);
    }
}

void CustomTitleBar::toggleMaximize() {
    if (m_win->isMaximized()) m_win->showNormal();
    else m_win->showMaximized();
    refreshMaximizeIcon();
}

void CustomTitleBar::refreshMaximizeIcon() { m_max->setText(m_win->isMaximized() ? "❐" : "□"); }

void CustomTitleBar::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) {
        m_drag = e->globalPosition().toPoint() - m_win->frameGeometry().topLeft();
        m_dragging = true;
        e->accept();
    }
}

void CustomTitleBar::mouseMoveEvent(QMouseEvent *e) {
    if (m_dragging && (e->buttons() & Qt::LeftButton)) {
        if (m_win->isMaximized()) {
            m_win->showNormal();
            refreshMaximizeIcon();
            m_drag = QPoint(m_win->width() / 2, height() / 2);
        }
        m_win->move(e->globalPosition().toPoint() - m_drag);
        e->accept();
    }
}

void CustomTitleBar::mouseReleaseEvent(QMouseEvent *) { m_dragging = false; }

void CustomTitleBar::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) toggleMaximize();
}

} // namespace bc
