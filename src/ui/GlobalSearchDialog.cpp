#include "GlobalSearchDialog.h"
#include "../core/I18n.h"

#include <QVBoxLayout>

namespace bc {

GlobalSearchDialog::GlobalSearchDialog(const ChatHistoryManager *history, QWidget *parent)
    : QDialog(parent), m_history(history) {
    setWindowTitle(bc::tr("search.global_title"));
    resize(560, 420);
    auto *layout = new QVBoxLayout(this);
    m_input = new QLineEdit;
    m_input->setPlaceholderText(bc::tr("search.global_placeholder"));
    connect(m_input, &QLineEdit::textChanged, this, &GlobalSearchDialog::onTextChanged);
    layout->addWidget(m_input);
    m_count = new QLabel;
    layout->addWidget(m_count);
    m_results = new QListWidget;
    connect(m_results, &QListWidget::itemActivated, this, &GlobalSearchDialog::onItemActivated);
    layout->addWidget(m_results, 1);
    m_input->setFocus();
}

void GlobalSearchDialog::onTextChanged(const QString &textIn) {
    m_results->clear();
    const QString text = textIn.trimmed();
    if (text.size() < 2) {
        m_count->clear();
        return;
    }
    const auto results = m_history->searchAll(text);
    m_count->setText(bc::tr("search.global_count_fmt", {{"n", int(results.size())}}));
    for (const SearchResult &r : results) {
        QString snippet = r.entry["text"].toString();
        if (snippet.size() > 90) snippet = snippet.left(90) + "…";
        const QString ts = r.entry["timestamp"].toString();
        const QString icon = r.scope == "channel" ? "#" : "💬";
        QString label = QStringLiteral("%1 %2 — %3: %4").arg(icon, r.roomLabel, r.entry["author"].toString("?"), snippet);
        if (!ts.isEmpty()) label += QStringLiteral("   (%1)").arg(ts);
        auto *item = new QListWidgetItem(label);
        item->setData(Qt::UserRole, r.scope);
        item->setData(Qt::UserRole + 1, r.roomKey);
        item->setData(Qt::UserRole + 2, r.entry["text"].toString());
        m_results->addItem(item);
    }
}

void GlobalSearchDialog::onItemActivated(QListWidgetItem *item) {
    if (!item) return;
    emit resultActivated(item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toString(),
                         item->data(Qt::UserRole + 2).toString());
    accept();
}

} // namespace bc
