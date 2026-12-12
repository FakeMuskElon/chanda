#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>

class QListWidget;
class QListWidgetItem;
class QLabel;
class QToolButton;

class CodexPins final : public QWidget {
    Q_OBJECT
public:
    CodexPins(const QString &thread, const QJsonObject &local, QWidget *parent);
    void setThread(const QString &thread);
    QJsonObject localState() const;
    void pin(const QJsonArray &messages, int index);
    static int locate(const QJsonArray &messages, const QJsonObject &pin);

signals:
    void jumpRequested(const QJsonObject &pin);

private:
    void append(const QString &key, const QJsonObject &pin);
    void renamePin();
    void removePin();
    void save(const QString &key, const QJsonObject &pin);
    void updateActions();

    QString group;
    QListWidget *list;
    QLabel *hint;
    QToolButton *rename, *remove;
};
