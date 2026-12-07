#include "pdf_tab.hpp"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPdfDocument>
#include <QPdfPageNavigator>
#include <QPdfSelection>
#include <QPdfView>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
constexpr int pageLimit = 200;
} // namespace

PdfTab::PdfTab(const QString &path, int page, QWidget *parent)
    : QWidget(parent), filePath(path), document(new QPdfDocument(this)), view(new QPdfView(this)),
      pageNumber(new QSpinBox(this)), message(new QLabel(this)), passwordButton(new QToolButton(this)),
      codexButton(new QToolButton(this)), capture(new QTimer(this)) {
    setObjectName("pdfTab");
    view->setObjectName("pdfView");
    view->setDocument(document);
    view->setPageMode(QPdfView::PageMode::MultiPage);
    view->setZoomMode(QPdfView::ZoomMode::FitToWidth);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 0, 2, 0);
    auto *bar = new QHBoxLayout;
    auto *previous = new QToolButton(this);
    auto *next = new QToolButton(this);
    previous->setArrowType(Qt::LeftArrow);
    previous->setToolTip("Предыдущая страница");
    previous->setAccessibleName(previous->toolTip());
    next->setArrowType(Qt::RightArrow);
    next->setToolTip("Следующая страница");
    next->setAccessibleName(next->toolTip());
    pageNumber->setObjectName("pdfPageNumber");
    pageNumber->setAccessibleName("Страница PDF");
    pageNumber->setKeyboardTracking(false);
    bar->addWidget(previous);
    bar->addWidget(pageNumber);
    bar->addWidget(next);
    connect(previous, &QToolButton::clicked, pageNumber, &QSpinBox::stepDown);
    connect(next, &QToolButton::clicked, pageNumber, &QSpinBox::stepUp);
    connect(pageNumber, &QSpinBox::valueChanged, this, [this](int value) {
        if (document->status() == QPdfDocument::Status::Ready)
            view->pageNavigator()->jump(value - 1, {});
    });
    connect(view->pageNavigator(), &QPdfPageNavigator::currentPageChanged, this, [this](int value) {
        const QSignalBlocker silence(pageNumber);
        pageNumber->setValue(value + 1);
    });
    const auto zoomButton = [&](const QString &text, const QString &label, qreal scale) {
        auto *button = new QToolButton(this);
        button->setText(text);
        button->setAccessibleName(label);
        button->setToolTip(label);
        bar->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, scale] {
            if (document->status() != QPdfDocument::Status::Ready)
                return;
            const auto width = document->pagePointSize(qMax(0, currentPage())).width();
            const auto current = view->zoomMode() == QPdfView::ZoomMode::Custom || width <= 0 ? view->zoomFactor() :
                (view->viewport()->width() - view->documentMargins().left() - view->documentMargins().right()) / width;
            view->setZoomMode(QPdfView::ZoomMode::Custom);
            view->setZoomFactor(qBound<qreal>(0.15, current * scale, 6));
        });
    };
    zoomButton("−", "Уменьшить масштаб", 1 / 1.25);
    zoomButton("+", "Увеличить масштаб", 1.25);
    auto *fit = new QToolButton(this);
    fit->setText("По ширине");
    bar->addWidget(fit);
    connect(fit, &QToolButton::clicked, this, [this] { view->setZoomMode(QPdfView::ZoomMode::FitToWidth); });
    passwordButton->setText("Ввести пароль");
    passwordButton->hide();
    bar->addWidget(passwordButton);
    connect(passwordButton, &QToolButton::clicked, this, [this, page] {
        bool confirmed = false;
        const auto password = QInputDialog::getText(this, "Пароль PDF", "Пароль документа", QLineEdit::Password, {}, &confirmed);
        if (confirmed) {
            document->close();
            document->setPassword(password);
            load(page);
        }
    });
    bar->addStretch(1);
    codexButton->setObjectName("sourceCodexButton");
    codexButton->setText("Codex");
    codexButton->setToolTip("Открыть чат с документом");
    codexButton->hide();
    connect(codexButton, &QToolButton::clicked, this, &PdfTab::startCapture);
    bar->addWidget(codexButton);
    layout->addLayout(bar);
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    layout->addWidget(message);
    layout->addWidget(view, 1);
    capture->setInterval(0);
    connect(capture, &QTimer::timeout, this, &PdfTab::capturePage);
    load(page);
}

QString PdfTab::path() const { return filePath; }
int PdfTab::currentPage() const { return view->pageNavigator()->currentPage(); }

void PdfTab::load(int page) {
    const auto error = document->load(filePath);
    const bool ready = error == QPdfDocument::Error::None && document->pageCount() > 0;
    const bool password = error == QPdfDocument::Error::IncorrectPassword;
    passwordButton->setVisible(password);
    codexButton->setEnabled(ready);
    pageNumber->setEnabled(ready);
    view->setVisible(ready);
    message->setVisible(!ready);
    if (!ready) {
        message->setText(password ? "Для открытия этого PDF нужен пароль." : "Не удалось открыть PDF.");
        return;
    }
    pageNumber->setRange(1, document->pageCount());
    pageNumber->setSuffix(QString(" / %1").arg(document->pageCount()));
    view->pageNavigator()->jump(qBound(0, page, document->pageCount() - 1), {});
}

void PdfTab::startCapture() {
    if (capture->isActive() || document->status() != QPdfDocument::Status::Ready || !document->pageCount())
        return;
    visiblePage = qBound(0, currentPage(), document->pageCount() - 1);
    nextPage = -1;
    remaining = CodexSource::textLimit;
    excerpts.clear();
    captureTruncated = document->pageCount() > pageLimit;
    codexButton->setEnabled(false);
    message->setText("Подготовка контекста PDF…");
    message->show();
    capture->start();
}

void PdfTab::capturePage() {
    const auto count = document->pageCount();
    const auto end = qMin(count, pageLimit);
    if (nextPage < end && remaining > 48) {
        const int page = nextPage < 0 ? visiblePage : nextPage;
        if (nextPage++ >= 0 && page == visiblePage)
            return;
        auto text = document->getAllText(page).text().trimmed();
        if (text.isEmpty())
            return;
        const auto heading = QString("Страница %1\n").arg(page + 1);
        const auto limit = remaining - heading.size() - 2;
        if (text.size() > limit) {
            captureTruncated = true;
            text.truncate(limit - int(text.at(limit - 1).isHighSurrogate()));
        }
        remaining -= heading.size() + text.size() + 2;
        excerpts.insert(page, heading + text);
        return;
    }
    capture->stop();
    codexButton->setEnabled(true);
    message->hide();
    const auto title = QFileInfo(filePath).fileName();
    CodexSource source{title, filePath, QString("Открыта страница %1 из %2.").arg(visiblePage + 1).arg(count), {}, {}};
    if (captureTruncated || nextPage < end)
        source.note += " Текст длинного документа включён частично.";
    source.text = QStringList(excerpts.values()).join("\n\n");
    if (!excerpts.contains(visiblePage)) {
        const auto size = document->pagePointSize(visiblePage).scaled(QSizeF(1600, 1600), Qt::KeepAspectRatio).toSize();
        if (!size.isEmpty()) {
            source.image = document->render(visiblePage, size);
            if (!source.image.isNull()) {
                QPainter fill(&source.image);
                fill.setCompositionMode(QPainter::CompositionMode_DestinationOver);
                fill.fillRect(source.image.rect(), Qt::white);
                source.note += " На открытой странице нет доступного текста. Приложено её изображение.";
            }
        }
    }
    if (source.text.isEmpty() && source.image.isNull()) {
        message->setText("Не удалось получить текст или изображение PDF.");
        message->show();
        return;
    }
    emit sourceReady(std::move(source));
}
