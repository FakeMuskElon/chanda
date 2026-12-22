#include "mail_attachment.hpp"
#include "mail_message.hpp"
#include "files.hpp"
#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#endif

namespace MailAttachmentView {
static constexpr auto setting = "mail/externalAttachments";

bool external() {
    return QSettings(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++").value(setting,true).toBool();
}

void setExternal(bool enabled) {
    QSettings(QSettings::IniFormat,QSettings::UserScope,"Listva","Listva C++").setValue(setting,enabled);
}

bool canOpen(const QString &name) {
    static const auto blocked = QStringLiteral(
        "exe com scr pif bat cmd ps1 psm1 psd1 vbs vbe js jse wsf wsh hta msi msp mst msix appx "
        "appinstaller application cpl dll ocx reg inf scf lnk url website library-ms search-ms "
        "settingcontent-ms chm jar sh desktop command app gadget").split(' ');
    const auto suffix = QFileInfo(name).suffix().toLower();
    if (!Files::validName(name) || blocked.contains(suffix)) return false;
#ifdef Q_OS_WIN
    if (!suffix.isEmpty() && AssocIsDangerous(("." + suffix).toStdWString().c_str())) return false;
#endif
    return true;
}

static bool launch(QWidget *parent, const QString &path) {
#ifdef Q_OS_WIN
    const auto file = QDir::toNativeSeparators(path).toStdWString();
    const auto owner = reinterpret_cast<HWND>(parent->winId());
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.hwnd = owner;
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpFile = file.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!QFileInfo(path).suffix().isEmpty()) {
        if (ShellExecuteExW(&info)) return true;
        const auto error = GetLastError();
        if (error == ERROR_CANCELLED) return false;
        if (error != ERROR_NO_ASSOCIATION && reinterpret_cast<INT_PTR>(info.hInstApp) != SE_ERR_NOASSOC) {
            QMessageBox::warning(parent,"Вложение",QString("Не удалось открыть файл. Код Windows %1.").arg(error));
            return false;
        }
    }
    const OPENASINFO choice{file.c_str(), nullptr, OAIF_EXEC};
    const auto result = SHOpenWithDialog(owner,&choice);
    if (SUCCEEDED(result)) return true;
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return false;
#else
    if (QDesktopServices::openUrl(QUrl::fromLocalFile(path))) return true;
#endif
    QMessageBox::warning(parent,"Вложение","Не удалось открыть файл. Сохраните его и выберите программу вручную.");
    return false;
}

void open(QWidget *parent, const MailAttachment &part) {
    if (!Files::validName(part.name)) {
        QMessageBox::warning(parent,"Вложение","Недопустимое имя файла.");
        return;
    }
    QTemporaryDir temp;
    if (!temp.isValid()) {
        QMessageBox::warning(parent,"Вложение","Не удалось создать временную папку.");
        return;
    }
    const auto path = temp.filePath("preview_" + part.name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        file.write(part.bytes) != part.bytes.size() || !file.flush()) {
        QMessageBox::warning(parent,"Вложение",file.errorString());
        return;
    }
    file.close();
    const auto openExternal = [&](QWidget *owner) {
        if (!canOpen(part.name)) {
            QMessageBox::warning(owner,"Вложение","Этот тип файла может запускать программы. "
                                 "Прямое открытие из почты отключено.");
            return false;
        }
#ifdef Q_OS_WIN
        // Mark the temporary copy as originating outside the local machine.
        QFile zone(path + ":Zone.Identifier");
        const QByteArray mark("[ZoneTransfer]\r\nZoneId=3\r\n");
        if (!zone.open(QIODevice::WriteOnly) || zone.write(mark) != mark.size() || !zone.flush()) {
            if (QMessageBox::question(owner,"Вложение","Не удалось пометить файл как полученный из интернета. "
                    "Открыть его, если доверяете отправителю?",QMessageBox::Yes|QMessageBox::No,
                    QMessageBox::No) != QMessageBox::Yes) return false;
        }
        zone.close();
#endif
        if (!launch(owner,path)) return false;
        temp.setAutoRemove(false);
        QObject::connect(qApp,&QCoreApplication::aboutToQuit,qApp,[path] {
            if (QFile::remove(path)) QDir().rmdir(QFileInfo(path).absolutePath());
        });
        return true;
    };
    if (external()) {
        openExternal(parent);
        return;
    }
    ::Files::Entry entry;
    entry.path = path;
    entry.name = part.name;
    entry.size = part.bytes.size();
    const auto content = ::Files::preview({}, entry);
    QDialog dialog(parent);
    dialog.setObjectName("attachmentPreview");
    dialog.setWindowTitle(part.name);
    dialog.resize(740, 540);
    auto *layout = new QVBoxLayout(&dialog);
    if (!content.image.isNull()) {
        auto *picture = new QLabel(&dialog);
        picture->setAlignment(Qt::AlignCenter);
        picture->setPixmap(QPixmap::fromImage(content.image).scaled(700,460,Qt::KeepAspectRatio,Qt::SmoothTransformation));
        layout->addWidget(picture,1);
    } else {
        auto *text = new QPlainTextEdit(&dialog);
        text->setReadOnly(true);
        text->setPlainText(content.text);
        layout->addWidget(text,1);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    auto *openButton = buttons->addButton("Открыть в приложении…", QDialogButtonBox::ActionRole);
    QObject::connect(openButton,&QPushButton::clicked,&dialog,[&] {
        if (openExternal(&dialog)) dialog.accept();
    });
    layout->addWidget(buttons);
    dialog.exec();
}
}
