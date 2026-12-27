// Globalna pretraga kroz celu sačuvanu istoriju (svi kanali + privatni).
#pragma once
#include "../core/ChatHistory.h"

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>

namespace bc {
class GlobalSearchDialog : public QDialog {
    Q_OBJECT
public:
    GlobalSearchDialog(const ChatHistoryManager *history, QWidget *parent = nullptr);
    QLineEdit *input() const { return m_input; }
    QListWidget *results() const { return m_results; }
    QLabel *countLabel() const { return m_count; }
    void activateForTest(QListWidgetItem *it) { onItemActivated(it); }

signals:
    void resultActivated(const QString &scope, const QString &roomKey, const QString &text);

private:
    void onTextChanged(const QString &text);
    void onItemActivated(QListWidgetItem *item);

    const ChatHistoryManager *m_history;
    QLineEdit *m_input;
    QLabel *m_count;
    QListWidget *m_results;
};
} // namespace bc
