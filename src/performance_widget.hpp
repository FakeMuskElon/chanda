#pragma once

#include <QFrame>
#include <memory>

class QLabel;
class QProgressBar;
class QShowEvent;
class QHideEvent;
class QTimer;
class PerformanceMetrics;

class PerformanceWidget final : public QFrame {
    Q_OBJECT
public:
    explicit PerformanceWidget(int initialPage, QWidget *parent = nullptr);
    ~PerformanceWidget() override;

signals:
    void pageChanged(int page);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void step(int direction);
    void refresh();
    void showReading(const QString &primary, const QString &secondary = {}, int percent = -1,
                     const QString &detail = {});

    int page;
    QLabel *title;
    QLabel *primaryLabel;
    QLabel *secondaryLabel;
    QProgressBar *bar;
    QTimer *timer;
    std::unique_ptr<PerformanceMetrics> metrics;
};
