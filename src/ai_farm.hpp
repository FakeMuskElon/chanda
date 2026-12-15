#pragma once
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

class AiFarm final : public QWidget {
    Q_OBJECT
public:
    AiFarm(const QString &folder, const QJsonObject &saved, QWidget *parent = nullptr,
           QNetworkAccessManager *transport = nullptr);
    ~AiFarm() override;
    QJsonObject state() const;
    QString folder() const { return project.path(); }
    bool busy() const { return !pending.isEmpty(); }
signals:
    void codexRequested(const QString &folder, const QString &task);
private:
    QString packet() const;
    void configure();
    void send();
    void updateControls();
    void addResult(const QJsonObject &entry);
    void saveNote();
    void loadNotes();
    QDir project;
    QNetworkAccessManager *network;
    QList<QCheckBox *> recipients;
    QList<QNetworkReply *> pending;
    QPlainTextEdit *context, *task;
    QTabWidget *answers;
    QPushButton *submit, *stop, *useAnswer, *toCodex;
    QLabel *status;
    QJsonArray results;
};
