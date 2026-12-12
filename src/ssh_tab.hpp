#pragma once

#include <QWidget>

class ExtensionPackage;
class QLineEdit;
class QSpinBox;
class QLabel;
class QPushButton;
class QProcess;
class QTimer;
class QVBoxLayout;

class SshTab final : public QWidget {
public:
    SshTab(ExtensionPackage *package, QWidget *parent);
    ~SshTab() override;

private:
    void startSession();
    void attachTerminal();
    void updateControls();

    ExtensionPackage *package;
    QVBoxLayout *layout;
    QWidget *form, *terminal = nullptr;
    QLineEdit *host, *user, *key;
    QSpinBox *port;
    QPushButton *connectButton, *disconnectButton;
    QLabel *status;
    QProcess *process;
    QTimer *poll;
    bool disconnected = false;
};
