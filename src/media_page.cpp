#include "media_plugin.hpp"

#include <QAudioOutput>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QShortcut>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVideoWidget>

namespace {
QString playbackTime(qint64 milliseconds) {
    const auto seconds = milliseconds / 1000;
    return QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QImage readFolderArt(const QFileInfo &file) {
    const QStringList names{file.completeBaseName(), "cover", "folder", "front", "artist"};
    for (const auto &name : names) {
        for (const auto &suffix : {".jpg", ".jpeg", ".png"}) {
            QImageReader reader(file.dir().filePath(name + suffix));
            const auto size = reader.size();
            if (!size.isValid())
                continue;
            reader.setScaledSize(size.scaled(240, 160, Qt::KeepAspectRatio));
            if (const auto image = reader.read(); !image.isNull())
                return image;
        }
    }
    return {};
}

class PlaylistPage final : public MediaPage {
public:
    PlaylistPage(QWidget *pageParent, const QStringList &extensions) : MediaPage(pageParent) {
        setObjectName("mediaPage");
        auto *layout = new QVBoxLayout(this);
        auto *video = new QVideoWidget(this);
        video->setObjectName("mediaVideo");
        video->hide();
        layout->addWidget(video, 1);
        cover = new QLabel(this);
        cover->setObjectName("mediaCover");
        cover->setAlignment(Qt::AlignCenter);
        cover->hide();
        layout->addWidget(cover);
        track = new QLabel(this);
        track->setTextFormat(Qt::PlainText);
        track->setAlignment(Qt::AlignCenter);
        track->setWordWrap(true);
        layout->addWidget(track);
        queue = new QListWidget(this);
        queue->setObjectName("mediaPlaylist");
        queue->setAccessibleName("Плей-лист");
        layout->addWidget(queue, 1);
        auto *actions = new QHBoxLayout;
        auto *add = new QToolButton(this);
        add->setText("Добавить файлы…");
        auto *remove = new QToolButton(this);
        remove->setObjectName("removeTrack");
        remove->setText("Убрать из плей-листа");
        remove->setEnabled(false);
        actions->addWidget(add);
        actions->addWidget(remove);
        actions->addStretch();
        layout->addLayout(actions);
        QStringList patterns;
        for (const auto &suffix : extensions)
            patterns << "*." + suffix;
        connect(add, &QToolButton::clicked, this, [this, patterns] {
            const auto paths = QFileDialog::getOpenFileNames(this, "Добавить в плей-лист", {},
                "Аудио и видео (" + patterns.join(' ') + ')');
            for (const auto &path : paths)
                enqueue(path);
        });
        connect(queue, &QListWidget::currentRowChanged, remove, [remove](int row) { remove->setEnabled(row >= 0); });
        connect(remove, &QToolButton::clicked, this, [this] { removeSelected(); });
        auto *del = new QShortcut(QKeySequence::Delete, queue);
        del->setContext(Qt::WidgetShortcut);
        connect(del, &QShortcut::activated, this, [this] { removeSelected(); });
        connect(queue, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) { loadTrack(item, true); });
        error = new QLabel(this);
        error->setTextFormat(Qt::PlainText);
        error->setWordWrap(true);
        error->hide();
        layout->addWidget(error);

        auto *controls = new QHBoxLayout;
        play = new QToolButton(this);
        play->setText("Пуск");
        play->setEnabled(false);
        auto *seek = new QSlider(Qt::Horizontal, this);
        seek->setAccessibleName("Позиция воспроизведения");
        seek->setEnabled(false);
        seek->setRange(0, 1000);
        auto *time = new QLabel("0:00 / 0:00", this);
        auto *volume = new QSlider(Qt::Horizontal, this);
        volume->setAccessibleName("Громкость");
        volume->setToolTip("Громкость");
        volume->setRange(0, 100);
        volume->setValue(80);
        volume->setMaximumWidth(110);
        controls->addWidget(play);
        controls->addWidget(seek, 1);
        controls->addWidget(time);
        controls->addWidget(new QLabel("Громкость", this));
        controls->addWidget(volume);
        layout->addLayout(controls);

        auto *audio = new QAudioOutput(this);
        audio->setVolume(volume->value() / 100.0f);
        player = new QMediaPlayer(this);
        player->setObjectName("mediaPlayback");
        player->setAudioOutput(audio);
        player->setVideoOutput(video);
        connect(player, &QMediaPlayer::hasVideoChanged, this, [this, video] {
            video->setVisible(player->hasVideo());
            showMetadata();
        });
        connect(player, &QMediaPlayer::metaDataChanged, this, [this] { showMetadata(); });
        connect(player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::EndOfMedia && current) {
                if (auto *next = queue->item(queue->row(current) + 1))
                    loadTrack(next, true);
            }
        });
        connect(play, &QToolButton::clicked, this, [this] {
            if (player->playbackState() == QMediaPlayer::PlayingState)
                player->pause();
            else
                player->play();
        });
        connect(player, &QMediaPlayer::playbackStateChanged, play, [this](QMediaPlayer::PlaybackState state) {
            play->setText(state == QMediaPlayer::PlayingState ? "Пауза" : "Пуск");
        });
        const auto refresh = [this, seek, time] {
            const auto duration = player->duration();
            seek->setEnabled(player->isSeekable() && duration > 0);
            if (!seek->isSliderDown())
                seek->setValue(duration > 0 ? int(1000 * player->position() / duration) : 0);
            time->setText(playbackTime(player->position()) + " / " + playbackTime(duration));
        };
        connect(player, &QMediaPlayer::durationChanged, this, refresh);
        connect(player, &QMediaPlayer::positionChanged, this, refresh);
        connect(player, &QMediaPlayer::seekableChanged, this, refresh);
        connect(seek, &QSlider::sliderReleased, this, [this, seek] {
            player->setPosition(player->duration() * seek->value() / 1000);
        });
        connect(volume, &QSlider::valueChanged, audio, [audio](int value) { audio->setVolume(value / 100.0f); });
        connect(player, &QMediaPlayer::errorOccurred, error, [this](QMediaPlayer::Error, const QString &detail) {
            error->setText("Не удалось воспроизвести файл. " + detail);
            error->show();
        });
    }

    void enqueue(const QString &path) override {
        auto *item = new QListWidgetItem(QFileInfo(path).fileName(), queue);
        item->setData(Qt::UserRole, path);
        item->setToolTip(QDir::toNativeSeparators(path));
        if (!current)
            loadTrack(item, true);
    }

private:
    void removeSelected() {
        const int row = queue->currentRow();
        if (row < 0)
            return;
        const bool active = queue->item(row) == current;
        const bool playing = player->isPlaying();
        if (active)
            current = nullptr;
        delete queue->takeItem(row);
        if (active)
            loadTrack(queue->item(qMin(row, queue->count() - 1)), playing);
    }

    void loadTrack(QListWidgetItem *item, bool autoplay) {
        if (current)
            current->setIcon({});
        current = item;
        player->stop();
        error->hide();
        const QFileInfo file(item ? item->data(Qt::UserRole).toString() : QString());
        folderArt = item ? readFolderArt(file) : QImage{};
        if (item) {
            queue->setCurrentItem(item);
            item->setIcon(style()->standardIcon(QStyle::SP_MediaVolume));
        }
        play->setEnabled(item != nullptr);
        player->setSource(item ? QUrl::fromLocalFile(file.absoluteFilePath()) : QUrl{});
        showMetadata();
        if (item && autoplay) {
            player->setPosition(0);
            player->play();
        }
    }

    void showMetadata() {
        const auto metadata = player->metaData();
        auto title = metadata.stringValue(QMediaMetaData::Title);
        if (title.isEmpty() && current)
            title = QFileInfo(current->data(Qt::UserRole).toString()).fileName();
        auto artist = metadata.stringValue(QMediaMetaData::ContributingArtist);
        if (artist.isEmpty())
            artist = metadata.stringValue(QMediaMetaData::AlbumArtist);
        QStringList parts{title, artist, metadata.stringValue(QMediaMetaData::AlbumTitle)};
        parts.removeAll({});
        track->setText(current ? parts.join(" · ") : QString{});
        auto image = metadata.value(QMediaMetaData::CoverArtImage).value<QImage>();
        if (image.isNull())
            image = folderArt;
        const bool showCover = current && !player->hasVideo() && !image.isNull();
        cover->setVisible(showCover);
        if (showCover)
            cover->setPixmap(QPixmap::fromImage(image.scaled(240, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        else
            cover->clear();
    }

    QMediaPlayer *player;
    QListWidget *queue;
    QListWidgetItem *current = nullptr;
    QToolButton *play;
    QLabel *track, *cover, *error;
    QImage folderArt;
};
} // namespace

class PlayerPlugin final : public QObject, public MediaPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CHANDA_MEDIA_PLUGIN_IID)
    Q_INTERFACES(MediaPlugin)
public:
    MediaPage *createPage(QWidget *parent, const QStringList &extensions) override {
        return new PlaylistPage(parent, extensions);
    }
};

#include "media_page.moc"
