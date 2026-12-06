#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QWidget>
#include <functional>
#include <memory>

class QComboBox;
class QDialog;
class QImage;
class QMimeData;
class QTemporaryDir;
class QTimer;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QTextBrowser;

class Codex final : public QWidget {
    Q_OBJECT
public:
    Codex(const QString &folder, const QJsonObject &state, QWidget *parent = nullptr);
    ~Codex() override;
    QString folder() const { return directory; }
    QString threadId() const { return thread; }
    QJsonObject state() const;
    void activate();
    void showHistory();

signals:
    void openConversation(const QString &thread);
    void titleChanged(const QString &title);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    using Reply = std::function<void(const QJsonObject &, const QString &)>;
    void start();
    void send();
    void login();
    void stop();
    void read();
    void request(const QString &method, const QJsonObject &params, Reply callback);
    void packet(const QJsonObject &data);
    void notification(const QString &method, const QJsonObject &data);
    void serverRequest(const QString &method, const QJsonObject &params, const QJsonValue &id);
    void write(const QJsonObject &data);
    void models(const QString &cursor = {});
    void efforts();
    void readThread();
    void readPage(const QString &cursor);
    void restoreMessages(const QJsonArray &turns);
    bool attachImages(const QMimeData &data);
    void addImage(QImage image);
    void updateAttachments();
    void startTurn(const QJsonArray &content);
    void loadHistory(QJsonArray items, const QString &cursor);
    void addMessage(const QString &role, const QString &text);
    void render();
    void updateControls();
    void checkAccount();
    void setStatus(const QString &text);

    QString directory, thread, turn, loginId, preferredModel, preferredEffort;
    QProcess process;
    QByteArray input;
    QHash<int, Reply> pending;
    int nextId = 0;
    bool ready = false, running = false, authorized = false, resumed = false, started = false;
    bool historyPending = false, stopping = false, reading = false;
    QSet<QString> historyCursors;
#ifdef Q_OS_WIN
    void *jobHandle = nullptr;
#endif
    QJsonArray transcript, modelList;
    QStringList sent;
    int historyPosition = 0;
    QString currentItem, currentText, draft;
    QHash<QString, QString> commandContext;
    QHash<QString, QDialog *> requests;
    QTimer *streaming = nullptr;
    QSplitter *panes = nullptr;
    QComboBox *model = nullptr, *effort = nullptr, *access = nullptr;
    QTextBrowser *chat = nullptr;
    QWidget *attachmentTray = nullptr;
    QList<QByteArray> attachments;
    std::unique_ptr<QTemporaryDir> imageFiles;
    QPlainTextEdit *compose = nullptr, *activity = nullptr;
    QLabel *status = nullptr;
    QPushButton *connectButton = nullptr, *sendButton = nullptr, *stopButton = nullptr;
    QPushButton *historyButton = nullptr;
};