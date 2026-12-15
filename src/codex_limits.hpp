#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QTimer>

class QLabel;
class QPushButton;
class QScrollArea;

class CodexLimits final : public QDialog {
    Q_OBJECT
public:
    explicit CodexLimits(QWidget *parent);
    bool loading() const { return timeout.isActive(); }
    void refresh();
    void display(const QJsonObject &reply, const QString &error);

signals:
    void refreshRequested();
    void timedOut();

private:
    QScrollArea *usage;
    QLabel *status;
    QPushButton *reload;
    QTimer timeout, nextUpdate;
};
