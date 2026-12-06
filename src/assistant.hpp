#pragma once

#include <QDialog>
#include <QDir>
#include <QLockFile>

class Codex;
class QLabel;
class QComboBox;
class QTimer;

class AssistantDialog final : public QDialog {
public:
    static QString workspace();
    static bool ownsThread(const QString &folder, const QString &id);
    explicit AssistantDialog(const QString &folder, QWidget *parent);
    QString error() const { return openingError; }
    void showChat();
    void save();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void copyRollout(const QString &path);

    QDir directory;
    QLockFile lock;
    QString openingError, snapshotError;
    Codex *chat = nullptr;
    QLabel *warning = nullptr;
    QComboBox *character = nullptr;
    QTimer *autosave = nullptr;
};
