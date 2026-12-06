#pragma once

#include <QDialog>
#include <QDir>
#include <QLockFile>
#include <memory>

class AssistantMascot;
class Codex;
class QCheckBox;
class QLabel;
class QComboBox;
class QTimer;

class AssistantDialog final : public QDialog {
public:
    static QString workspace();
    static bool ownsThread(const QString &folder, const QString &id);
    explicit AssistantDialog(const QString &folder, QWidget *parent);
    ~AssistantDialog() override;
    QString error() const { return openingError; }
    void showChat();
    void dismiss();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void save();
    void queueSave();
    void updateMascot();
    void copyRollout(const QString &path);

    QDir directory;
    QLockFile lock;
    QString openingError, snapshotError;
    Codex *chat = nullptr;
    QLabel *warning = nullptr;
    QComboBox *character = nullptr;
    QCheckBox *showClip = nullptr;
    QTimer *autosave = nullptr;
    std::unique_ptr<AssistantMascot> mascot;
};
