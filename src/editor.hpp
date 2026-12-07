#pragma once

#include <QStringConverter>
#include <QWidget>

class QAction;
class QLabel;
class QLineEdit;
class QShortcut;
class EditorSurface;

class TextEditor final : public QWidget {
    Q_OBJECT
public:
    explicit TextEditor(const QString &path, QWidget *parent = nullptr);
    QString load();
    QString path() const;
    QString title() const;
    bool modified() const;
    bool confirmClose();
    void focusText();

signals:
    void titleChanged(const QString &title);
    void saved(const QString &path);

private:
    bool save();
    void showFind();
    void find(bool backwards);
    void updateFormat();

    QString filePath;
    QString syntaxName;
    QByteArray diskHash;
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    QString eol = QStringLiteral("\n");
    bool bom = false, mixedEol = false;
    EditorSurface *edit = nullptr;
    QAction *saveAction = nullptr;
    QShortcut *closeFind = nullptr;
    QWidget *findBar = nullptr;
    QLineEdit *query = nullptr;
    QLabel *findStatus = nullptr, *format = nullptr;
    QAction *structureAction = nullptr;
};
