#pragma once

#include "editor_syntax.hpp"

#include <QMap>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QTimer>

class FoldMargin;

class EditorSurface final : public QPlainTextEdit {
public:
    explicit EditorSurface(QWidget *parent);
    EditorLanguage configureSyntax(const QString &path, QStringView text, bool allowFolding = true);
    void foldAll(bool collapse);
    void reveal(const QTextCursor &cursor);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    friend class FoldMargin;
    struct Region { int opening, lastHidden; };
    void rebuild();
    void applyFolds();
    void placeMargin();
    void toggleAt(int y);
    void paintMargin(QPaintEvent *event);
    int blockAt(int y) const;

    EditorLanguage language = EditorLanguage::Plain;
    EditorHighlighter *highlighter = nullptr;
    FoldMargin *margin;
    QTimer refreshTimer;
    QMap<int, Region> regions;
    QMap<int, QTextCursor> folded;
    bool hasHiddenBlocks = false;
    bool foldingEnabled = false;
};
