// Oglasna tabla - javne, trajne objave; čuva se lokalno u JSON-u.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QListWidget>
#include <QPushButton>
#include <QTextEdit>
#include <QWidget>

namespace bc {
class MessageBoardWidget : public QWidget {
    Q_OBJECT
public:
    MessageBoardWidget(const QString &storagePath, const QString &myNickname, QWidget *parent = nullptr);

    QJsonArray posts() const { return m_posts; }
    void setNickname(const QString &n) { m_nick = n; }
    void addPost(const QJsonObject &post, bool save = true);
    void syncPosts(const QJsonArray &posts);
    bool exportHistory(const QString &filepath, const QString &fmt = QStringLiteral("txt")) const;

    QTextEdit *inputEdit() const { return m_input; }
    QListWidget *listWidget() const { return m_list; }
    void postForTest() { onPostClicked(); }

signals:
    void postCreated(const QJsonObject &post);

private:
    void loadLocal();
    void saveLocal() const;
    void refreshList();
    void onPostClicked();

    QString m_path, m_nick;
    QJsonArray m_posts;
    QListWidget *m_list;
    QTextEdit *m_input;
};
} // namespace bc
