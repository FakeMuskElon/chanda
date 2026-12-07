#pragma once

#include <QDialog>
#include <QDir>
#include <QLockFile>
#include <memory>

class AssistantMascot;
class Codex;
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
    void noticeAction();

protected:
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void save();
    void queueSave();
    void positionBubble();
    void copyRollout(const QString &path);
    void chooseBentwireFolder();
    void populateCharacters(const QString &preferred = {});
    bool selectCharacter();

    QDir directory;
    QLockFile lock;
    QString openingError, snapshotError, characterError, bentwireFolder;
    QString activeCharacter = "clip";
    Codex *chat = nullptr;
    QLabel *warning = nullptr;
    QComboBox *character = nullptr;
    QTimer *autosave = nullptr;
    std::unique_ptr<AssistantMascot> mascot;
    bool tailOnLeft = false;
    int tailY = 100;
};
