#pragma once
#include "codex_source.hpp"
#include "mail_message.hpp"
#include <QWidget>
#include <functional>
class QLineEdit;
class QComboBox;
class QTreeWidget;
class QPlainTextEdit;
class QNetworkAccessManager;
class QPushButton;
class QLabel;
class QToolButton;

struct ProjectOrigin {
    MailMessage letter;
    QString accountKey, thread, excerpt;
    bool valid() const { return !letter.body.isEmpty() || !thread.isEmpty(); }
};

class OpenProjectTab final : public QWidget {
    Q_OBJECT
public:
    explicit OpenProjectTab(QWidget *parent=nullptr);
    void fromMail(ProjectOrigin source);
signals:
    void analyze(const CodexSource &source);
    void openOrigin(const QString &letterId,const QString &accountKey,const QString &thread);
private:
    using Result = std::function<void(QJsonObject,QString)>;
    void request(QString route,Result done,QByteArray method="GET",QJsonObject payload={});
    void login();
    void projectsPage(int number);
    void tasksPage(int number);
    void showTask(QJsonObject task);
    void edit(bool create,bool comment=false);
    void reset();
    QString key(qint64 task) const;
    QNetworkAccessManager *network;
    QWidget *panel;
    QLineEdit *server,*token,*query;
    QPushButton *connectButton,*previous,*next,*originButton,*draftButton,*change,*comment;
    QToolButton *ai;
    QComboBox *projects;
    QTreeWidget *tasks;
    QPlainTextEdit *details;
    QLabel *notice;
    QString base;
    QByteArray auth;
    QJsonObject current;
    ProjectOrigin pending;
    int page=1;
    bool busy=false,connected=false;
};
