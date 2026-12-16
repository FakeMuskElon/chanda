#pragma once

#include "mail_message.hpp"
#include <QWidget>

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
    bool importFile(const QString &path);

signals:
    void taskRequested(const MailMessage &letter, const QString &prompt);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void account();
    void reload();
    void select();
    void display(const MailMessage &letter);
    void updateActions();
    void addRow(const MailMessage &letter, quint32 uid = 0);
    void filter();
    void loadTasks();

    ImapClient *imap;
    QComboBox *section;
    QListWidget *list;
    QLineEdit *search;
    QPlainTextEdit *preview;
    QLabel *title, *details, *notice, *privacy;
    QPushButton *connectButton, *refresh, *summary, *reply, *task, *recap;
    MailMessage current;
    QList<MailMessage> files;
    QList<QPair<quint32, MailMessage>> inbox;
    bool listing = false, connected = false;
};
