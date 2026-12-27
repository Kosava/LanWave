#include "ImageViewerDialog.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QVBoxLayout>
#include <algorithm>

namespace bc {

ImageViewerDialog::ImageViewerDialog(const QString &path, const QString &name, QWidget *parent)
    : ImageViewerDialog(QList<GalleryImage>{{path, name, {}}}, 0, parent) {}

ImageViewerDialog::ImageViewerDialog(const QList<GalleryImage> &images, int index, QWidget *parent)
    : QDialog(parent), m_images(images) {
    resize(860, 620);
    auto *layout = new QVBoxLayout(this);
    auto *row = new QHBoxLayout;
    layout->addLayout(row);
    auto button = [this, row](const QString &text, const QKeySequence &key, auto action) {
        auto *b = new QPushButton(text);
        b->setAutoDefault(false);
        b->setToolTip(key.toString(QKeySequence::NativeText));
        connect(b, &QPushButton::clicked, this, action);
        connect(new QShortcut(key, this), &QShortcut::activated, this, action);
        row->addWidget(b);
    };
    button("‹", Qt::Key_Left, [this] { m_strip->setCurrentRow(qMax(0, m_strip->currentRow() - 1)); });
    m_caption = new QLabel;
    row->addWidget(m_caption);
    button("›", Qt::Key_Right, [this] {
        m_strip->setCurrentRow(qMin(m_strip->count() - 1, m_strip->currentRow() + 1));
    });
    row->addStretch();
    button("−", Qt::Key_Minus, [this] { scaleImage(0.8); });
    m_percent = new QLabel;
    row->addWidget(m_percent);
    button("+", Qt::Key_Plus, [this] { scaleImage(1.25); });
    button("Uklopi", Qt::Key_0, [this] { scaleImage(0); });
    button("Ceo ekran", Qt::Key_F11, [this] { isFullScreen() ? showNormal() : showFullScreen(); });
    button("Sačuvaj kao…", QKeySequence::Save, [this] { saveAs(); });

    m_scroll = new QScrollArea;
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    m_label = new QLabel;
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_label, &QWidget::customContextMenuRequested, this, &ImageViewerDialog::showContextMenu);
    m_scroll->setWidget(m_label);
    layout->addWidget(m_scroll, 1);

    m_strip = new QListWidget;
    m_strip->setFlow(QListView::LeftToRight);
    m_strip->setFocusPolicy(Qt::NoFocus);
    m_strip->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_strip->setIconSize(QSize(78, 56));
    m_strip->setFixedHeight(98);
    for (const auto &image : images) {
        auto *item = new QListWidgetItem(QIcon(image.thumbnail), QString(), m_strip);
        item->setSizeHint(QSize(90, 62));
        item->setToolTip(image.filename.toHtmlEscaped());
    }
    m_strip->setVisible(images.size() > 1);
    layout->addWidget(m_strip);
    connect(m_strip, &QListWidget::currentRowChanged, this, &ImageViewerDialog::loadImage);
    if (!images.isEmpty()) m_strip->setCurrentRow(qBound(0, index, int(images.size()) - 1));
}

void ImageViewerDialog::loadImage(int index) {
    if (index < 0 || index >= m_images.size()) return;
    const auto &entry = m_images.at(index);
    m_path = entry.path;
    m_filename = entry.filename.isEmpty() ? QFileInfo(m_path).fileName() : QFileInfo(entry.filename).fileName();
    setWindowTitle(m_filename);
    m_caption->setText(QStringLiteral("%1 / %2").arg(index + 1).arg(m_images.size()));
    m_original = QPixmap(m_path);
    if (!imageLoaded()) {
        m_label->setText("Slika nije dostupna.");
        m_label->adjustSize();
        m_percent->clear();
        return;
    }
    scaleImage(0);
}

void ImageViewerDialog::scaleImage(double factor) {
    if (!imageLoaded()) return;
    m_fit = factor == 0;
    const auto area = m_scroll->maximumViewportSize();
    const auto size = m_original.size();
    const double fit = std::min({1.0, double(area.width()) / size.width(), double(area.height()) / size.height()});
    m_zoom = m_fit ? fit : qBound(qMin(0.05, fit), m_zoom * factor, 8.0);
    const auto target = (size * m_zoom).expandedTo(QSize(1, 1));
    m_label->setScaledContents(m_zoom > 1);
    m_label->setPixmap(m_zoom >= 1 ? m_original : m_original.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_label->resize(target);
    m_percent->setText(QString::number(qRound(m_zoom * 100)) + "%");
}

void ImageViewerDialog::resizeEvent(QResizeEvent *event) {
    QDialog::resizeEvent(event);
    if (m_fit) scaleImage(0);
}

void ImageViewerDialog::showContextMenu(const QPoint &pos) {
    QMenu menu(this);
    auto *save = menu.addAction("Sačuvaj kao…");
    if (menu.exec(m_label->mapToGlobal(pos)) == save) saveAs();
}

void ImageViewerDialog::saveAs() {
    const QString target = QFileDialog::getSaveFileName(this, "Sačuvaj sliku kao", m_filename);
    if (target.isEmpty() || QFileInfo(target) == QFileInfo(m_path)) return;
    QFile source(m_path);
    QSaveFile output(target);
    if (source.open(QIODevice::ReadOnly) && output.open(QIODevice::WriteOnly)) {
        while (!source.atEnd()) {
            const auto chunk = source.read(65536);
            if (chunk.isEmpty() || output.write(chunk) != chunk.size()) break;
        }
        if (source.atEnd() && source.error() == QFile::NoError && output.error() == QFile::NoError && output.commit()) return;
    }
    QMessageBox::warning(this, "Greška", "Čuvanje slike nije uspelo.");
}

} // namespace bc
