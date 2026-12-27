#include "MessageBoardWidget.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QSet>
#include <QVBoxLayout>
#include <algorithm>

namespace bc {

MessageBoardWidget::MessageBoardWidget(const QString &storagePath, const QString &myNickname, QWidget *parent)
    : QWidget(parent), m_path(storagePath), m_nick(myNickname) {
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel("<b>Oglasna tabla</b> — javne, trajne obavesti"));
    m_list = new QListWidget;
    layout->addWidget(m_list, 1);

    auto *row = new QHBoxLayout;
    m_input = new QTextEdit;
    m_input->setFixedHeight(60);
    auto *btn = new QPushButton("Objavi");
    connect(btn, &QPushButton::clicked, this, &MessageBoardWidget::onPostClicked);
    row->addWidget(m_input, 1);
    row->addWidget(btn);
    layout->addLayout(row);

    loadLocal();
}

void MessageBoardWidget::loadLocal() {
    QFile f(m_path);
    if (f.exists() && f.open(QIODevice::ReadOnly)) {
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isArray()) m_posts = doc.array();
    }
    refreshList();
}

void MessageBoardWidget::saveLocal() const {
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QFile f(m_path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(m_posts).toJson(QJsonDocument::Indented));
}

void MessageBoardWidget::refreshList() {
    m_list->clear();
    QList<QJsonObject> sorted;
    for (const auto &v : m_posts) sorted.append(v.toObject());
    std::stable_sort(sorted.begin(), sorted.end(), [](const QJsonObject &a, const QJsonObject &b) {
        return a["timestamp"].toString() > b["timestamp"].toString();
    });
    for (const auto &p : sorted) {
        const QString ts = p["timestamp"].toString();
        const QDateTime dt = QDateTime::fromString(ts, Qt::ISODate);
        const QString fmt = dt.isValid() ? dt.toString("dd.MM.yyyy HH:mm") : ts;
        m_list->addItem(QStringLiteral("[%1] %2:\n%3\n").arg(fmt, p["author"].toString("?"), p["text"].toString()));
    }
}

void MessageBoardWidget::onPostClicked() {
    const QString text = m_input->toPlainText().trimmed();
    if (text.isEmpty()) return;
    QJsonObject post{{"author", m_nick},
                     {"text", text},
                     {"timestamp", QDateTime::currentDateTime().toString(Qt::ISODate)}};
    addPost(post, true);
    emit postCreated(post);
    m_input->clear();
}

void MessageBoardWidget::addPost(const QJsonObject &post, bool save) {
    m_posts.append(post);
    refreshList();
    if (save) saveLocal();
}

void MessageBoardWidget::syncPosts(const QJsonArray &posts) {
    QSet<QString> existing;
    for (const auto &v : std::as_const(m_posts))
        existing.insert(v.toObject()["author"].toString() + '\x1f' + v.toObject()["timestamp"].toString());
    bool changed = false;
    for (const auto &v : posts) {
        const QJsonObject o = v.toObject();
        const QString key = o["author"].toString() + '\x1f' + o["timestamp"].toString();
        if (!existing.contains(key)) {
            m_posts.append(o);
            existing.insert(key);
            changed = true;
        }
    }
    if (changed) {
        refreshList();
        saveLocal();
    }
}

bool MessageBoardWidget::exportHistory(const QString &filepath, const QString &fmt) const {
    QString content;
    if (fmt == "html") {
        QStringList lines{"<html><body><h2>Oglasna tabla — LanWave</h2>"};
        for (const auto &v : m_posts) {
            const QJsonObject p = v.toObject();
            lines << QStringLiteral("<p><b>%1</b> <i>(%2)</i><br>%3</p>")
                         .arg(p["author"].toString(), p["timestamp"].toString(), p["text"].toString());
        }
        lines << "</body></html>";
        content = lines.join('\n');
    } else {
        QStringList lines;
        for (const auto &v : m_posts) {
            const QJsonObject p = v.toObject();
            lines << QStringLiteral("[%1] %2: %3").arg(p["timestamp"].toString(), p["author"].toString(), p["text"].toString());
        }
        content = lines.join('\n');
    }
    QFile f(filepath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(content.toUtf8());
    return true;
}

} // namespace bc
