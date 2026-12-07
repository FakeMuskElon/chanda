#include "media_plugin.hpp"

#include <QAudioOutput>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaPlayer>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVideoWidget>

namespace {
QString playbackTime(qint64 milliseconds) {
    const auto seconds = milliseconds / 1000;
    return QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
} // namespace

class PlayerPlugin final : public QObject, public MediaPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CHANDA_MEDIA_PLUGIN_IID)
    Q_INTERFACES(MediaPlugin)

public:
    QWidget *createPage(const QString &path, QWidget *parent) override {
        auto *page = new QWidget(parent);
        page->setObjectName("mediaPage");
        page->setWindowTitle(QFileInfo(path).fileName());
        auto *layout = new QVBoxLayout(page);
        auto *video = new QVideoWidget(page);
        video->setObjectName("mediaVideo");
        video->hide();
        layout->addWidget(video, 1);
        auto *track = new QLabel(QFileInfo(path).fileName(), page);
        track->setTextFormat(Qt::PlainText);
        track->setAlignment(Qt::AlignCenter);
        track->setWordWrap(true);
        layout->addWidget(track, 1);
        auto *error = new QLabel(page);
        error->setTextFormat(Qt::PlainText);
        error->setWordWrap(true);
        error->hide();
        layout->addWidget(error);

        auto *controls = new QHBoxLayout;
        auto *play = new QToolButton(page);
        play->setText("Пуск");
        auto *seek = new QSlider(Qt::Horizontal, page);
        seek->setAccessibleName("Позиция воспроизведения");
        seek->setEnabled(false);
        seek->setRange(0, 1000);
        auto *time = new QLabel("0:00 / 0:00", page);
        auto *volume = new QSlider(Qt::Horizontal, page);
        volume->setAccessibleName("Громкость");
        volume->setToolTip("Громкость");
        volume->setRange(0, 100);
        volume->setValue(80);
        volume->setMaximumWidth(110);
        controls->addWidget(play);
        controls->addWidget(seek, 1);
        controls->addWidget(time);
        controls->addWidget(new QLabel("Громкость", page));
        controls->addWidget(volume);
        layout->addLayout(controls);

        auto *audio = new QAudioOutput(page);
        audio->setVolume(volume->value() / 100.0f);
        auto *player = new QMediaPlayer(page);
        player->setObjectName("mediaPlayback");
        player->setAudioOutput(audio);
        player->setVideoOutput(video);
        connect(player, &QMediaPlayer::hasVideoChanged, page, [player, video, track] {
            video->setVisible(player->hasVideo());
            track->setVisible(!player->hasVideo());
        });
        connect(play, &QToolButton::clicked, page, [player] {
            if (player->playbackState() == QMediaPlayer::PlayingState)
                player->pause();
            else
                player->play();
        });
        connect(player, &QMediaPlayer::playbackStateChanged, play, [play](QMediaPlayer::PlaybackState state) {
            play->setText(state == QMediaPlayer::PlayingState ? "Пауза" : "Пуск");
        });
        const auto refresh = [player, seek, time] {
            const auto duration = player->duration();
            seek->setEnabled(player->isSeekable() && duration > 0);
            if (!seek->isSliderDown())
                seek->setValue(duration > 0 ? int(1000 * player->position() / duration) : 0);
            time->setText(playbackTime(player->position()) + " / " + playbackTime(duration));
        };
        connect(player, &QMediaPlayer::durationChanged, page, refresh);
        connect(player, &QMediaPlayer::positionChanged, page, refresh);
        connect(player, &QMediaPlayer::seekableChanged, page, refresh);
        connect(seek, &QSlider::sliderReleased, page, [player, seek] {
            player->setPosition(player->duration() * seek->value() / 1000);
        });
        connect(volume, &QSlider::valueChanged, audio, [audio](int value) { audio->setVolume(value / 100.0f); });
        connect(player, &QMediaPlayer::errorOccurred, error, [error](QMediaPlayer::Error, const QString &detail) {
            error->setText("Не удалось воспроизвести файл. " + detail);
            error->show();
        });
        player->setSource(QUrl::fromLocalFile(path));
        player->play();
        return page;
    }
};

#include "media_page.moc"
