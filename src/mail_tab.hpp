#pragma once

#include "mail_message.hpp"
#include "openproject.hpp"
#include <QWidget>
#include "mail_compose.hpp"
class Codex;
class QStackedLayout;
class QTreeWidget;
class QTreeWidgetItem;

class ImapClient;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QShowEvent;

class MailTab final : public QWidget {
    Q_OBJECT
public:
    explicit MailTab(QWidget *parent);
    void enableMailboxChat(bool enabled);
    void enableProjects(bool enabled);
    void showLinkedThread(const QString &key,const QString &thread);
    void openMailboxChat(QString thread);
    void answerTask(const MailMessage &letter, const QString &answer);
    bool importFile(const QString &path);

signals:
    void newMail();
    void createProjectTask(const ProjectOrigin &source);
    void mailboxChatRequested();
    void taskRequested(const MailMessage &letter, const QString &prompt);

protected:
    void showEvent(QShowEvent *event) override;

private:
    QStackedLayout *pages;
    QPushButton *chatButton,*projectButton;
    Codex *mailChat = nullptr;
    QString chatAccount;
    void closeMailboxChat();
    void compose(Compose::Mode mode, MailMessage letter, QString answer = {});
    void account();
    void startAccount(const QString &host, quint16 port);
    void restoreAccount();
    void forgetPassword();
    void persistAccount(bool remember);
    QPushButton *forgetButton, *saveButton;
    QString credentialTarget, savedTarget, imapHost;
    quint16 imapPort = 0;
    bool rememberAfterLogin = false, manualLogin = false;
    void changeFolder();
    void resetFolders();
    void addFolder(const QByteArray &wire, const QString &separator, const QByteArray &flags);
    void showMember();
    QTreeWidget *folders;
    QTreeWidgetItem *inboxItem;
    QComboBox *order, *members;
    QPushButton *more;
    QList<QPushButton *> responseButtons;
    MailAccount accountData;
    Compose::Contacts contacts;
    QByteArray mailbox = "INBOX", sentFolder;
    int unreadInbox = 0;
    quint32 nextUid = 0, selectedUid = 0;
    int limit = 100;
    bool composing = false, mailboxReady = false;
    QList<QPair<quint32, MailMessage>> pending;
    std::function<void()> pendingCompose;
    void reload();
    void select();
    void display(const MailMessage &letter);
    MailMessage taskLetter() const;
    void updateActions();
    void addRow(const MailMessage &letter, quint32 uid = 0);
    void filter();
    void loadTasks();

    ImapClient *imap;
    int section = 0;
    QListWidget *list;
    QWidget *attachmentPanel;
    QListWidget *attachments;
    void showAttachment(bool save);
    QLineEdit *search;
    QPlainTextEdit *preview;
    QLabel *title, *details, *notice, *privacy;
    QPushButton *connectButton, *refresh, *summary, *reply, *task, *recap;
    MailMessage current;
    QList<MailMessage> files;
    QList<QPair<quint32, MailMessage>> inbox;
    bool listing = false, connected = false;
};
