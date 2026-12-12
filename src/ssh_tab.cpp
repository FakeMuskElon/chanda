#include "ssh_tab.hpp"
#include "extension_package.hpp"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>
#include <windows.h>

namespace {
struct TerminalWindow {
    DWORD pid;
    HWND handle = nullptr;
};

BOOL CALLBACK findTerminal(HWND window, LPARAM parameter) {
    auto &target = *reinterpret_cast<TerminalWindow *>(parameter);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    wchar_t kind[64];
    if (pid == target.pid && GetClassNameW(window, kind, 64) && wcscmp(kind, L"PuTTY") == 0) {
        target.handle = window;
        return FALSE;
    }
    return TRUE;
}
}

SshTab::SshTab(ExtensionPackage *extension, QWidget *parent) : QWidget(parent), package(extension) {
    setObjectName("sshTab");
    layout = new QVBoxLayout(this);
    form = new QWidget(this);
    auto *fields = new QFormLayout(form);
    host = new QLineEdit(form);
    host->setObjectName("sshHost");
    host->setPlaceholderText("server.example.org");
    port = new QSpinBox(form);
    port->setRange(1, 65535);
    port->setValue(22);
    port->setObjectName("sshPort");
    user = new QLineEdit(form);
    user->setObjectName("sshUser");
    user->setPlaceholderText("Можно ввести в терминале");
    key = new QLineEdit(form);
    key->setPlaceholderText("Необязательно");
    auto *keyRow = new QHBoxLayout;
    keyRow->addWidget(key);
    auto *browse = new QPushButton("Выбрать…", form);
    keyRow->addWidget(browse);
    fields->addRow("Сервер", host);
    fields->addRow("Порт", port);
    fields->addRow("Пользователь", user);
    fields->addRow("Ключ PuTTY (.ppk)", keyRow);
    layout->addWidget(form);
    auto *bar = new QHBoxLayout;
    connectButton = new QPushButton("Подключиться", this);
    connectButton->setObjectName("sshConnect");
    disconnectButton = new QPushButton("Отключиться", this);
    status = new QLabel(this);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    bar->addWidget(connectButton);
    bar->addWidget(disconnectButton);
    bar->addWidget(status, 1);
    layout->addLayout(bar);
    layout->addStretch();
    process = new QProcess(this);
    poll = new QTimer(this);
    poll->setInterval(30);
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, "Приватный ключ PuTTY", {}, "PuTTY (*.ppk)");
        if (!path.isEmpty())
            key->setText(QDir::toNativeSeparators(path));
    });
    connect(host, &QLineEdit::returnPressed, connectButton, &QPushButton::click);
    connect(user, &QLineEdit::returnPressed, connectButton, &QPushButton::click);
    connect(connectButton, &QPushButton::clicked, this, &SshTab::startSession);
    connect(disconnectButton, &QPushButton::clicked, this, [this] {
        disconnected = true;
        process->kill();
    });
    connect(package, &ExtensionPackage::changed, this, [this] {
        status->setText(package->ready() ? QString{} : package->message());
        updateControls();
    });
    connect(poll, &QTimer::timeout, this, &SshTab::attachTerminal);
    connect(process, &QProcess::started, poll, qOverload<>(&QTimer::start));
    connect(process, &QProcess::stateChanged, this, &SshTab::updateControls);
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            status->setText("Не удалось запустить SSH-клиент. " + process->errorString());
    });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        poll->stop();
        delete terminal;
        terminal = nullptr;
        form->show();
        status->setText(disconnected || code == 0 ? "Соединение закрыто." : "SSH-соединение прервано.");
        updateControls();
    });
    updateControls();
    host->setFocus();
}

SshTab::~SshTab() {
    process->disconnect(this);
    poll->stop();
    if (process->state() != QProcess::NotRunning) {
        process->kill();
        process->waitForFinished(3000);
    }
}

void SshTab::updateControls() {
    const bool running = process->state() != QProcess::NotRunning;
    form->setEnabled(!running);
    connectButton->setVisible(!running);
    connectButton->setEnabled(!package->busy());
    disconnectButton->setVisible(running);
}

void SshTab::startSession() {
    if (process->state() != QProcess::NotRunning)
        return;
    if (!package->ready()) {
        package->start();
        status->setText(package->message());
        return;
    }
    const auto name = host->text().trimmed();
    QHostAddress address;
    const auto hostname = QString::fromLatin1(QUrl::toAce(name));
    static const QRegularExpression dns(R"(^[A-Za-z0-9_][A-Za-z0-9._-]*$)");
    if (!address.setAddress(name) && !dns.match(hostname).hasMatch()) {
        status->setText("Укажите имя сервера или IP-адрес.");
        return;
    }
    QStringList args{"-ssh", "-P", QString::number(port->value())};
    if (!user->text().trimmed().isEmpty())
        args << "-l" << user->text().trimmed();
    if (!key->text().isEmpty()) {
        const QFileInfo file(key->text());
        if (!file.isFile()) {
            status->setText("Файл ключа недоступен.");
            return;
        }
        args << "-i" << file.absoluteFilePath();
    }
    args << (address.isNull() ? hostname : address.toString());
    disconnected = false;
    setWindowTitle("SSH · " + name);
    status->setText("Открывается терминал…");
    process->start(QDir(ExtensionPackage::directory(ExtensionPackage::Kind::Ssh)).filePath("putty.exe"), args);
}

void SshTab::attachTerminal() {
    TerminalWindow target{static_cast<DWORD>(process->processId())};
    EnumWindows(findTerminal, reinterpret_cast<LPARAM>(&target));
    if (!target.handle)
        return;
    poll->stop();
    auto *window = QWindow::fromWinId(reinterpret_cast<WId>(target.handle));
    if (!window) {
        process->kill();
        return;
    }
    terminal = QWidget::createWindowContainer(window, this);
    terminal->setObjectName("sshTerminal");
    terminal->setFocusPolicy(Qt::StrongFocus);
    layout->insertWidget(layout->count() - 1, terminal, 1);
    form->hide();
    status->setText(windowTitle());
    terminal->show();
    if (isVisible())
        terminal->setFocus();
}
