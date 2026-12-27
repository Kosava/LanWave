// Prilagođena traka naslova za frameless glavni prozor.
#pragma once
#include <QLabel>
#include <QPoint>
#include <QToolButton>
#include <QWidget>

namespace bc {
class CustomTitleBar : public QWidget {
    Q_OBJECT
public:
    CustomTitleBar(QWidget *window, const QString &title, QWidget *parent = nullptr);
    void setTitle(const QString &t) { m_title->setText(t); }
    void refreshMaximizeIcon();
protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
private:
    void toggleMaximize();
    QWidget *m_win;
    QLabel *m_title;
    QToolButton *m_max;
    QPoint m_drag;
    bool m_dragging = false;
};
} // namespace bc
