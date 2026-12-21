#include "window.hpp"
#include "portable.hpp"
#include "updates.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QMessageBox>
#include <QSettings>
#include <QTranslator>

int main(int argc, char **argv) {
#ifdef CHANDA_WEB_BROWSER
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
#endif
    QApplication app(argc, argv);
    app.setOrganizationName("Listva");
    app.setApplicationName("Chanda");
    app.setApplicationVersion(CHANDA_VERSION);
    app.setApplicationDisplayName(QStringLiteral("чанда %1").arg(app.applicationVersion()));
    app.setWindowIcon(QIcon(":/assets/chanda.png"));

    QTranslator qtText;
    const auto translations = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (qtText.load(":/i18n/qtbase_ru.qm") || qtText.load("qtbase_ru", translations))
        app.installTranslator(&qtText);

    QCommandLineParser args;
#ifdef Q_OS_WIN
    // The verified, staged copy waits for the old process to release its files.
    const auto command = app.arguments();
    if (command.size() == 3 && command[1] == "--apply-update")
        return Updates::apply(command[2].toLongLong());
    if (command.size() == 3 && command[1] == "--updated-from") {
        Updates::cleanUp(command[2]);
        QCommandLineOption updated("updated-from", {}, "ticket");
        updated.setFlags(QCommandLineOption::HiddenFromHelp);
        args.addOption(updated);
    }
#endif
    args.setApplicationDescription("чанда — файловый менеджер");
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("path", "Папка, ZIP-архив, PDF или текстовый файл при запуске.", "[path]");
    args.process(app);

    if (const auto data = Portable::dataDirectory(); !data.isEmpty()) {
        if (!QDir().mkpath(data) || !QFileInfo(data).isWritable()) {
            QMessageBox::critical(nullptr, "чанда", "Не удалось открыть папку настроек portable-версии. "
                "Распакуйте ZIP в папку, в которую можно записывать файлы.");
            return 1;
        }
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, data);
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, data);
    }

    Window window(args.positionalArguments().value(0));
    window.show();
    return app.exec();
}
