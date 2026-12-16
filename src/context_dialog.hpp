#pragma once

#include <QDialog>
#include <QDir>

class QLabel;
class QCheckBox;
class QPushButton;
class QListWidget;
class QPlainTextEdit;

class ContextDialog final : public QDialog {
    Q_OBJECT
public:
    ContextDialog(const QString &folder, const QString &excerpt, bool canAttach, QWidget *parent);
    void selectStorage(const QString &path);

signals:
    void attachRequested(const QString &note);

private:
    void refresh();
    void saveNote();
    QString key;
    QDir storage;
    QCheckBox *local;
    QPushButton *save;
    QLabel *location;
    QListWidget *notes;
    QPlainTextEdit *editor;
};
