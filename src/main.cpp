#include "window.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QTranslator>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("Listva");
    app.setApplicationName("Chanda");
    app.setApplicationDisplayName("чанда");
    app.setApplicationVersion(CHANDA_VERSION);
    app.setWindowIcon(QIcon(":/assets/chanda.png"));

    QTranslator qtText;
    const auto translations = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (qtText.load(":/i18n/qtbase_ru.qm") || qtText.load("qtbase_ru", translations))
        app.installTranslator(&qtText);

    QCommandLineParser args;
    args.setApplicationDescription("чанда — файловый менеджер");
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("path", "Папка, ZIP-архив или текстовый файл при запуске.", "[path]");
    args.process(app);

    Window window(args.positionalArguments().value(0));
    window.show();
    return app.exec();
}
