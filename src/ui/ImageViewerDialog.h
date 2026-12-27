#pragma once
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QScrollArea>

namespace bc {

struct GalleryImage {
    QString path, filename;
    QPixmap thumbnail;
};

class ImageViewerDialog : public QDialog {
    Q_OBJECT
public:
    ImageViewerDialog(const QString &imagePath, const QString &filename = QString(), QWidget *parent = nullptr);
    ImageViewerDialog(const QList<GalleryImage> &images, int index, QWidget *parent = nullptr);
    bool imageLoaded() const { return !m_original.isNull(); }

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void loadImage(int index);
    void scaleImage(double factor);
    void showContextMenu(const QPoint &pos);
    void saveAs();

    QList<GalleryImage> m_images;
    QString m_path, m_filename;
    QScrollArea *m_scroll;
    QLabel *m_label, *m_caption, *m_percent;
    QListWidget *m_strip;
    QPixmap m_original;
    double m_zoom = 1;
    bool m_fit = true;
};

} // namespace bc
