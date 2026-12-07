#pragma once

#include "codex_source.hpp"
#include <QMap>
#include <QWidget>

class QLabel;
class QPdfDocument;
class QPdfView;
class QSpinBox;
class QTimer;
class QToolButton;

class PdfTab final : public QWidget {
    Q_OBJECT
public:
    explicit PdfTab(const QString &path, int page, QWidget *parent);
    QString path() const;
    int currentPage() const;

signals:
    void sourceReady(CodexSource source);

private:
    void load(int page);
    void startCapture();
    void capturePage();

    QString filePath;
    QPdfDocument *document;
    QPdfView *view;
    QSpinBox *pageNumber;
    QLabel *message;
    QToolButton *passwordButton;
    QToolButton *codexButton;
    QTimer *capture;
    QMap<int, QString> excerpts;
    int visiblePage = 0;
    int nextPage = 0;
    qsizetype remaining = 0;
    bool captureTruncated = false;
};
