#pragma once

#include "codex_source.hpp"
#include "mail_search.hpp"
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QPointer>
#include <QSet>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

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
class QTextCursor;
class CodexTranscript;
class QToolButton;
class CodexHistory;
class CodexLimits;
class CodexPins;

class Codex final : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Chat, Assistant, History };
    Codex(const QString &folder, const QJsonObject &state, QWidget *parent = nullptr, Mode mode = Mode::Chat);
    ~Codex() override;
    static QString executable();
    void setSource(CodexSource source);
    std::function<MailSearch::Session()> mailbox;
    bool hasSource() const { return pendingSource.has_value(); }
    void prepareDraft(const QString &prompt);
    void setMailFiles(const QStringList &names);
    bool isMailTask() const { return mailTask; }
    QString folder() const { return directory; }
    QString threadId() const { return thread; }
    bool readingHistory() const { return reading; }
    bool isWorking() const { return running || steering; }
    QJsonObject state() const;
    void activate();
    void scrollToLastMessage();
    void showHistory(bool allFolders = false);
    void showLimits();
    bool loadConversation(const QString &id);
    void applyConversationName(const QString &id, const QString &name);
    QString currentStatus() const;

signals:
    void farmRequested(const QString &folder, const QString &task);
    void linkRequested(const QUrl &url, bool reveal);
    void openConversation(const QString &folder, const QString &thread);
    void conversationRenamed(const QString &id, const QString &name);
    void emailAnswer(const QString &body);
    void threadIdentified();
    void respondingChanged(bool active);
    void promptEdited();
    void stateChanged();
    void rolloutAvailable(const QString &path);
    void titleChanged(const QString &title);

protected:
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    using Reply = std::function<void(const QJsonObject &, const QString &)>;
    void start();
    bool canSubmit() const;
    void send(bool clarify = false);
    void beginPrompt(const QString &message, QList<QByteArray> images, bool fromQueue);
    void steer(const QString &message);
    void sendNext();
    void acceptQueued();
    void clearDraft();
    void setReply(const QString &excerpt);
    QString replyText;
    QWidget *replyBar = nullptr;
    QLabel *replyPreview = nullptr;
    QTimer *holdMessage = nullptr;
    QPoint holdPoint;
    void recordPrompt(const QString &message, const QString &shown);
    void login();
    void stop();
    void read();
    int request(const QString &method, const QJsonObject &params, Reply callback);
    void packet(const QJsonObject &data);
    void notification(const QString &method, const QJsonObject &data);
    void serverRequest(const QString &method, const QJsonObject &params, const QJsonValue &id);
    void write(const QJsonObject &data);
    void models(const QString &cursor = {});
    void efforts();
    void readThread();
    void readPage(const QString &cursor);
    void finishHistory(const QString &message);
    void jumpToPin(const QJsonObject &pin);
    void saveContextNote(const QString &excerpt);
    void showFolderContext(const QString &excerpt);
    void restoreMessages(const QJsonArray &turns);
    bool attachImages(const QMimeData &data);
    void addImage(QImage image);
    void updateAttachments();
    void startTurn(const QJsonArray &content, bool withSource);
    void showSource();
    void clearSource();
    void loadHistory(bool reset);
    void loadLimits();
    void renameConversation(const QString &id, const QString &name, QWidget *parent,
                            std::function<void(const QString &)> renamed = {});
    void addReply(const QString &message, const QString &itemId);
    bool addOutputImages(const QJsonObject &item);
    void render();
    void showChoices(const QStringList &answers);
    void positionChoices();
    QList<QPushButton *> choices;
    bool positioningChoices = false;
    QString chosenReply;
    QString quoteText(QTextCursor cursor) const;
    void insertQuote(const QString &excerpt);
    void setRunning(bool active);
    void updateControls();
    void checkAccount();
    void updateWorkStatus();
    void setStatus(const QString &text, bool animate = false);

    const Mode mode;
    QString directory, thread, threadName, turn, loginId, preferredModel, preferredEffort, resumePath;
    QPointer<CodexHistory> history;
    QPointer<CodexLimits> limitsDialog;
    int limitsRequest = 0;
    QProcess process;
    QByteArray input;
    QHash<int, Reply> pending;
    int nextId = 0;
    bool ready = false, running = false, authorized = false, resumed = false, started = false;
    bool stopping = false, reading = false, renaming = false, contextMismatch = false;
    bool firstShow = true;
    bool steering = false, startingQueued = false, continueAfterSteer = false, interruptPending = false;
    quint64 submission = 0;
    QJsonArray queue;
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
    CodexPins *pins = nullptr;
    QJsonObject pendingJump;
    int treeWidth = 205;
    QComboBox *model = nullptr, *effort = nullptr, *access = nullptr;
    CodexTranscript *chat = nullptr;
    QWidget *attachmentTray = nullptr;
    QList<QByteArray> attachments;
    std::optional<CodexSource> pendingSource;
    QWidget *sourceBar = nullptr;
    QLabel *sourceCaption = nullptr;
    QToolButton *removeSource = nullptr;
    QToolButton *mailFilesButton = nullptr;
    QStringList mailFiles;
    QJsonArray withMailFiles(QJsonArray input) const;
    bool sourceConversation = false, mailTask = false;
    std::unique_ptr<QTemporaryDir> imageFiles;
    QPlainTextEdit *compose = nullptr, *activity = nullptr;
    QLabel *status = nullptr;
    QWidget *activityIndicator = nullptr;
    QPushButton *connectButton = nullptr, *sendButton = nullptr, *stopButton = nullptr;
    QPushButton *steerButton = nullptr;
    QToolButton *queueButton = nullptr;
    QPushButton *historyButton = nullptr, *renameButton = nullptr;
};
