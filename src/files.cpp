#include "files.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <filesystem>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStringDecoder>
#include <QBuffer>
#include <QTimeZone>
#include <cmath>
#include <algorithm>
#include <limits>
#include "miniz.h"
#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace Files {
namespace {
constexpr int SearchLimit = 5000;
constexpr int PreviewBytes = 16 * 1024;
constexpr qint64 ImageLimit = 24 * 1024 * 1024;

const QList<QPair<QString, QStringList>> types = {
    {"Фото", {"jpg", "jpeg", "heic", "heif", "dng", "cr2", "cr3", "nef", "arw", "raw", "jpe", "jfif", "raf", "orf", "rw2", "pef", "srw", "tiff", "tif", "avif"}},
    {"Графика", {"png", "gif", "webp", "svg", "bmp", "ico", "psd", "svgz", "ai", "eps", "tga"}},
    {"Документы", {"pdf", "doc", "docx", "odt", "rtf", "epub", "txt", "md", "log", "ini", "cfg", "docm", "fb2"}},
    {"Таблицы", {"xls", "xlsx", "xlsm", "ods", "csv", "tsv", "xlsb", "xlt", "xltx", "numbers"}},
    {"Презентации", {"ppt", "pptx", "odp", "pptm", "pps", "ppsx", "key"}},
    {"Аудио", {"mp3", "flac", "wav", "aac", "ogg", "m4a", "opus", "oga", "wma", "aiff"}},
    {"Видео", {"mp4", "mkv", "avi", "mov", "webm", "wmv", "m4v", "mpeg", "mpg", "mts", "m2ts"}},
    {"Архивы", {"zip", "7z", "rar", "tar", "gz", "xz", "bz2", "zst", "tgz"}},
    {"Код", {"c", "cc", "cpp", "cxx", "h", "hh", "hpp", "hxx", "cs", "rs", "go", "py", "pyw", "js",
             "mjs", "cjs", "ts", "jsx", "tsx", "html", "htm", "xhtml", "css", "scss", "less", "json",
             "jsonc", "geojson", "ipynb", "xml", "xsl", "xslt", "xsd", "xaml", "ui", "qrc", "plist",
             "yml", "yaml", "sh", "bash", "zsh", "fish", "ps1", "psm1", "psd1", "sql", "java", "kt",
             "kts", "scala", "rb", "php", "lua", "toml", "cmake", "bat", "cmd"}},
    {"Программы", {"exe", "msi", "appimage", "dmg", "deb", "rpm"}}
};

size_t zipRead(void *device, mz_uint64 offset, void *data, size_t count) {
    auto *input = static_cast<QFile *>(device);
    if (!input->seek(static_cast<qint64>(offset)))
        return 0;
    const auto read = input->read(static_cast<char *>(data), static_cast<qint64>(count));
    return read < 0 ? 0 : static_cast<size_t>(read);
}

size_t zipWrite(void *device, mz_uint64 offset, const void *data, size_t count) {
    auto *output = static_cast<QIODevice *>(device);
    if (output->pos() != static_cast<qint64>(offset))
        return 0;
    const auto written = output->write(static_cast<const char *>(data), static_cast<qint64>(count));
    return written < 0 ? 0 : static_cast<size_t>(written);
}

struct Zip {
    QFile file;
    mz_zip_archive reader{};
    bool open = false;

    explicit Zip(const QString &path) : file(path) {
        if (!file.open(QIODevice::ReadOnly))
            return;
        reader.m_pIO_opaque = &file;
        reader.m_pRead = zipRead;
        open = mz_zip_reader_init(&reader, file.size(), 0);
    }

    ~Zip() {
        if (open)
            mz_zip_reader_end(&reader);
    }

    QString name(mz_uint index) {
        const auto length = mz_zip_reader_get_filename(&reader, index, nullptr, 0);
        if (!length)
            return {};
        QByteArray bytes(length, '\0');
        mz_zip_reader_get_filename(&reader, index, bytes.data(), length);
        bytes.chop(1);
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString decoded = decoder(bytes);
        return decoder.hasError() ? QString::fromLatin1(bytes) : decoded;
    }
};

bool safeZipPath(const QString &name) {
    if (name.isEmpty() || name.contains(QChar::Null) || name.contains(':'))
        return false;
    const auto parts = name.split('/');
    return !parts.contains(QString{}) && !parts.contains(".") && !parts.contains("..");
}

bool include(const Entry &entry, const QString &query, bool hidden) {
    if (!hidden) {
        const auto parts = entry.relative.split('/');
        for (const auto &part : parts)
            if (part.startsWith('.'))
                return false;
    }
    return entry.name.contains(query, Qt::CaseInsensitive);
}

struct SearchFilter {
    Filter filter;
    QDate from, to;
    qint64 min = 0, max = 0;
    bool valid;
    explicit SearchFilter(const Filter &value) : filter(value),
        valid(parseFilter(filter, from, to, min, max)) {}

    bool collect(Listing &out, Entry entry, bool deep) const {
        if (deep && filter.active()) {
            const auto date = entry.modified.toLocalTime().date();
            if (entry.directory || entry.size < min || entry.size > max ||
                (from.isValid() && (!date.isValid() || date < from)) ||
                (to.isValid() && (!date.isValid() || date > to)))
                return true;
            const auto type = category(entry);
            ++out.available[type];
            if (!filter.types.isEmpty() && !filter.types.contains(type))
                return true;
        }
        if (deep && out.entries.size() == SearchLimit) {
            out.limited = true;
            return false;
        }
        out.entries.append(std::move(entry));
        return true;
    }
};

Listing listZip(const Location &where, const QString &query, bool deep, bool hidden, const Cancel &cancel,
                const SearchFilter &filter) {
    Listing out;
    Zip zip(where.path);
    if (!zip.open) {
        out.error = "Не удалось открыть ZIP.";
        return out;
    }
    const QString prefix = where.archiveFolder.isEmpty() ? QString{} : where.archiveFolder + '/';
    QSet<QString> seen;
    bool folderFound = where.archiveFolder.isEmpty();
    const auto total = mz_zip_reader_get_num_files(&zip.reader);
    for (mz_uint i = 0; i < total && !cancel->load(); ++i) {
        QString path = zip.name(i);
        path.replace('\\', '/');
        const bool folder = path.endsWith('/') || mz_zip_reader_is_file_a_directory(&zip.reader, i);
        if (path.endsWith('/'))
            path.chop(1);
        if (safeZipPath(path) && ((folder && path == where.archiveFolder) || path.startsWith(prefix)))
            folderFound = true;
        if (!path.startsWith(prefix) || !safeZipPath(path))
            continue;
        const QString tail = path.mid(prefix.size());
        if (tail.isEmpty())
            continue;
        const auto parts = tail.split('/');
        QString relative;
        for (qsizetype part = 0; part < parts.size(); ++part) {
            if (part)
                relative += '/';
            relative += parts[part];
            const bool inferred = part < parts.size() - 1;
            if (!deep && part > 0)
                break;
            Entry entry{parts[part], prefix + relative, relative, {}, 0, inferred || folder, false, -1};
            const QString key = relative + (entry.directory ? "/" : "");
            if (seen.contains(key) || !include(entry, query, hidden))
                continue;
            if (!inferred) {
                mz_zip_archive_file_stat stat{};
                if (mz_zip_reader_file_stat(&zip.reader, i, &stat)) {
                    entry.modified = QDateTime::fromSecsSinceEpoch(stat.m_time);
                    entry.size = static_cast<qint64>(qMin(stat.m_uncomp_size,
                        static_cast<mz_uint64>(std::numeric_limits<qint64>::max())));
                }
                if (!folder)
                    entry.zipIndex = static_cast<int>(i);
            }
            seen.insert(key);
            if (!filter.collect(out, std::move(entry), deep))
                return out;
        }
    }
    if (!folderFound)
        out.error = "Папка в архиве не найдена.";
    return out;
}

bool parseSize(const QString &value, qint64 &bytes) {
    if (value.trimmed().isEmpty())
        return true;
    static const QRegularExpression form(QStringLiteral(R"(^\s*(\d+(?:[.,]\d+)?)\s*([\p{L}]*)\s*$)"),
                                          QRegularExpression::UseUnicodePropertiesOption);
    const auto match = form.match(value);
    if (!match.hasMatch())
        return false;
    const QString unit = match.captured(2).toLower();
    const QStringList metric = {"кб", "мб", "гб", "тб", "kb", "mb", "gb", "tb"};
    const QStringList binary = {"киб", "миб", "гиб", "тиб", "kib", "mib", "gib", "tib"};
    auto factor = metric.indexOf(unit);
    double multiplier = 1;
    if (factor >= 0)
        multiplier = std::pow(1000, factor % 4 + 1);
    else if ((factor = binary.indexOf(unit)) >= 0)
        multiplier = std::pow(1024, factor % 4 + 1);
    else if (!unit.isEmpty() && unit != "б" && unit != "b")
        return false;
    bool ok = false;
    const double result = match.captured(1).replace(',', '.').toDouble(&ok) * multiplier;
    if (!ok || result >= static_cast<double>(std::numeric_limits<qint64>::max()))
        return false;
    bytes = static_cast<qint64>(result);
    return true;
}

QByteArray archiveBytes(const Location &where, const Entry &entry, int cap) {
    Zip zip(where.path);
    if (!zip.open || entry.zipIndex < 0
        || !mz_zip_reader_is_file_supported(&zip.reader, entry.zipIndex))
        return {};
    QString name = zip.name(entry.zipIndex);
    name.replace('\\', '/');
    if (name != entry.path)
        return {};
    auto *iter = mz_zip_reader_extract_iter_new(&zip.reader, entry.zipIndex, 0);
    if (!iter)
        return {};
    QByteArray data(cap, '\0');
    data.resize(mz_zip_reader_extract_iter_read(iter, data.data(), data.size()));
    mz_zip_reader_extract_iter_free(iter);
    return data;
}

QByteArray archiveWrite(const Location &where, const Entry &entry, QIODevice &output) {
    Zip zip(where.path);
    if (!zip.open || entry.zipIndex < 0)
        return "Не удалось прочитать ZIP.";
    QString name = zip.name(entry.zipIndex);
    name.replace('\\', '/');
    if (name != entry.path)
        return "Содержимое архива изменилось.";
    const bool success = mz_zip_reader_extract_to_callback(&zip.reader, entry.zipIndex, zipWrite, &output, 0);
    return success ? QByteArray{} : QByteArray("Ошибка распаковки ZIP.");
}

QImage scaledImage(QImageReader &reader) {
    const QSize size = reader.size();
    if (!size.isValid() || size.width() > 20000 || size.height() > 20000)
        return {};
    reader.setAutoTransform(true);
    reader.setScaledSize(size.scaled(QSize(640, 480), Qt::KeepAspectRatio).boundedTo(size));
    return reader.read();
}

bool exists(const QString &path) {
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

QString addToZip(mz_zip_archive &writer, const QFileInfo &info, const QString &name, QSet<QString> &added) {
    namespace fs = std::filesystem;
    if (!safeZipPath(name) || name.contains('\\'))
        return "Недопустимый путь в ZIP: " + name;
    // A recursive search can select both a directory and some of its children.
    if (added.contains(name))
        return {};
    added.insert(name);
    const auto path = info.filesystemAbsoluteFilePath();
    std::error_code ec;
    const auto status = fs::symlink_status(path, ec);
    if (ec)
        return name + " · " + QString::fromLocal8Bit(ec.message());
    if (fs::is_symlink(status) || info.isJunction())
        return "Архивирование ссылок не поддерживается: " + name;
    if (fs::is_directory(status)) {
        const auto directory = name + '/';
        if (!mz_zip_writer_add_mem(&writer, directory.toUtf8().constData(), nullptr, 0, 0))
            return "Не удалось добавить папку в ZIP: " + name;
        fs::directory_iterator it(path, ec), end;
        while (!ec && it != end) {
            const QFileInfo child(it->path());
            const auto error = addToZip(writer, child, directory + child.fileName(), added);
            if (!error.isEmpty())
                return error;
            it.increment(ec);
        }
        return ec ? name + " · " + QString::fromLocal8Bit(ec.message()) : QString{};
    }
    if (!fs::is_regular_file(status))
        return "Неподдерживаемый тип файла: " + name;
    QFile input(info.absoluteFilePath());
    if (!input.open(QIODevice::ReadOnly))
        return name + " · " + input.errorString();
    const auto bytes = input.size();
    const auto modified = static_cast<MZ_TIME_T>(info.lastModified().toSecsSinceEpoch());
    if (bytes < 0 || !mz_zip_writer_add_read_buf_callback(&writer, name.toUtf8().constData(), zipRead,
            &input, bytes, &modified, nullptr, 0, MZ_DEFAULT_COMPRESSION, nullptr, 0, nullptr, 0) ||
        input.error() != QFileDevice::NoError || input.pos() != bytes || input.size() != bytes)
        return "Не удалось добавить файл в ZIP: " + name;
    return {};
}

QString copyTree(const QString &source, const QString &target) {
    namespace fs = std::filesystem;
    const QFileInfo info(source);
    const auto from = info.filesystemAbsoluteFilePath();
    const auto to = QFileInfo(target).filesystemAbsoluteFilePath();
    std::error_code ec;
    const auto status = fs::symlink_status(from, ec);
    if (ec)
        return source + " · " + QString::fromLocal8Bit(ec.message());
    if (fs::is_symlink(status)) {
        fs::copy_symlink(from, to, ec);
    } else if (info.isJunction()) {
        return "Не удалось скопировать точку подключения: " + source;
    } else if (fs::is_regular_file(status)) {
        fs::copy_file(from, to, fs::copy_options::none, ec);
        if (!ec) {
            const auto time = fs::last_write_time(from, ec);
            if (!ec)
                fs::last_write_time(to, time, ec);
        }
    } else if (fs::is_directory(status)) {
        if (!QDir().mkdir(target))
            return "Не удалось создать папку: " + target;
        fs::directory_iterator it(from, ec), end;
        while (!ec && it != end) {
            const QFileInfo child(it->path());
            const auto error = copyTree(child.absoluteFilePath(), QDir(target).filePath(child.fileName()));
            if (!error.isEmpty())
                return error;
            it.increment(ec);
        }
        if (!ec)
            QFile::setPermissions(target, info.permissions());
    } else {
        return "Неподдерживаемый тип файла: " + source;
    }
    return ec ? source + " · " + QString::fromLocal8Bit(ec.message()) : QString{};
}

#ifdef Q_OS_WIN
Listing listWindows(const QString &root, const QString &query, bool deep, bool hidden,
                    const Cancel &cancel, const SearchFilter &filter) {
    Listing out;
    QStringList pending{root};
    while (!pending.isEmpty() && !cancel->load()) {
        const QString dir = pending.takeLast();
        const QString prefix = dir.endsWith('/') ? dir : dir + '/';
        QString native = QDir::toNativeSeparators(prefix + '*');
        if (!native.startsWith(QStringLiteral(R"(\\?\)")))
            native = native.startsWith(QStringLiteral(R"(\\)")) ?
                QStringLiteral(R"(\\?\UNC\)") + native.mid(2) : QStringLiteral(R"(\\?\)") + native;
        WIN32_FIND_DATAW data{};
        const HANDLE handle = FindFirstFileExW(reinterpret_cast<LPCWSTR>(native.utf16()), FindExInfoBasic,
                                                &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (handle == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND) {
                if (dir == root)
                    out.error = QString("Не удалось прочитать папку (Windows %1).").arg(error);
                else
                    ++out.skipped;
            }
            continue;
        }
        const auto close = qScopeGuard([handle] { FindClose(handle); });
        do {
            if (cancel->load())
                return out;
            const DWORD flags = data.dwFileAttributes;
            if (!hidden && (flags & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                continue;
            const auto name = QString::fromWCharArray(data.cFileName);
            if (name == "." || name == "..")
                continue;
            const bool folder = (flags & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const bool reparse = (flags & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (deep && folder && !reparse)
                pending.append(prefix + name);
            if (!name.contains(query, Qt::CaseInsensitive))
                continue;
            const QString path = prefix + name;
            const auto &time = data.ftLastWriteTime;
            const qint64 ticks = (qint64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
            const auto modified = QDateTime::fromMSecsSinceEpoch(ticks / 10000 - 11644473600000LL, QTimeZone::UTC);
            const auto size = (qint64(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            Entry entry{name, path, path.mid(root.size() + (root.endsWith('/') ? 0 : 1)),
                        modified, folder ? 0 : size, folder, reparse || name.endsWith(".lnk", Qt::CaseInsensitive), -1};
            if (!filter.collect(out, std::move(entry), deep))
                return out;
        } while (FindNextFileW(handle, &data));
        if (GetLastError() != ERROR_NO_MORE_FILES)
            ++out.skipped;
    }
    return out;
}
#endif
} // namespace

bool validName(const QString &part) {
    if (part.isEmpty() || part == "." || part == ".." || part.contains('/') || part.contains(QChar::Null))
        return false;
#ifdef Q_OS_WIN
    static const QRegularExpression reserved(
        QStringLiteral(R"(^(?:CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|(?:COM|LPT)[1-9¹²³])(?:\.|$))"),
        QRegularExpression::CaseInsensitiveOption);
    if (part.endsWith('.') || part.endsWith(' ') || reserved.match(part).hasMatch())
        return false;
    for (const auto ch : part)
        if (ch.unicode() < 32)
            return false;
    for (QChar ch : QStringLiteral("\\:*?\"<>|"))
        if (part.contains(ch))
            return false;
#endif
    return true;
}

QString category(const Entry &entry) {
    if (entry.directory)
        return "Папки";
    static const auto byExtension = [] {
        QHash<QString, QString> lookup;
        for (const auto &[label, suffixes] : types)
            for (const auto &suffix : suffixes)
                lookup.insert(suffix, label);
        return lookup;
    }();
    const auto dot = entry.name.lastIndexOf('.');
    if (dot < 0)
        return QStringLiteral("Другое");
    return byExtension.value(entry.name.sliced(dot + 1).toLower(), QStringLiteral("Другое"));
}

QStringList categories() {
    QStringList result;
    for (const auto &type : types)
        result.append(type.first);
    result.append("Другое");
    return result;
}

bool opensAsText(const QString &path) {
    const QFileInfo file(path);
    if (!file.isFile())
        return false;
    const auto name = file.fileName().toLower();
    const auto extension = file.suffix().toLower();
    static const QSet<QString> textNames{"readme", "license", "copying", "changelog", "authors", "makefile",
                                         "dockerfile", ".gitignore", ".gitattributes", ".editorconfig", ".env"};
    static const QSet<QString> textExtensions{"txt", "md", "markdown", "log", "ini", "cfg", "conf", "csv",
                                              "tsv", "jsonl", "ndjson", "rst", "env", "properties"};
    Entry entry;
    entry.name = name;
    const auto group = category(entry);
    if (textNames.contains(name) || textExtensions.contains(extension) || group == "Код")
        return true;
    return group == "Другое" &&
           QMimeDatabase().mimeTypeForFile(file, QMimeDatabase::MatchExtension).inherits("text/plain");
}

bool Filter::active() const {
    return !types.isEmpty() || !from.isEmpty() || !to.isEmpty() || !min.isEmpty() || !max.isEmpty();
}

bool parseFilter(const Filter &filter, QDate &from, QDate &to, qint64 &min, qint64 &max) {
    from = QDate::fromString(filter.from.trimmed(), "dd.MM.yyyy");
    to = QDate::fromString(filter.to.trimmed(), "dd.MM.yyyy");
    min = 0;
    max = std::numeric_limits<qint64>::max();
    return (filter.from.trimmed().isEmpty() || from.isValid())
        && (filter.to.trimmed().isEmpty() || to.isValid())
        && (!from.isValid() || !to.isValid() || from <= to)
        && parseSize(filter.min, min) && parseSize(filter.max, max) && min <= max;
}

Listing list(const Location &where, const QString &query, bool deep, bool hidden, const Cancel &cancel,
             const Filter &criteria) {
    SearchFilter filter(criteria);
    if (!filter.valid)
        return {};
    if (where.archive)
        return listZip(where, query, deep, hidden, cancel, filter);
#ifdef Q_OS_WIN
    return listWindows(where.path, query, deep, hidden, cancel, filter);
#else
    Listing out;
    if (!QFileInfo(where.path).isDir() || !QFileInfo(where.path).isReadable()) {
        out.error = "Папка недоступна.";
        return out;
    }
    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
    if (hidden)
        filters |= QDir::Hidden;
    const QDir root(where.path);
    QStringList pending{where.path};
    while (!pending.isEmpty() && !cancel->load()) {
        const QString directory = pending.takeLast();
        QDirIterator iterator(directory, filters);
        while (!cancel->load() && iterator.hasNext()) {
            iterator.next();
            const QFileInfo info = iterator.fileInfo();
            const bool folder = info.isDir();
            const bool link = info.isSymLink() || info.isJunction();
            if (deep && folder && !link) {
                if (info.isReadable())
                    pending.append(info.absoluteFilePath());
                else
                    ++out.skipped;
            }
            if (!info.fileName().contains(query, Qt::CaseInsensitive))
                continue;
            Entry entry{info.fileName(), info.absoluteFilePath(),
                root.relativeFilePath(info.absoluteFilePath()), info.lastModified(),
                folder ? 0 : info.size(), folder, link, -1};
            if (!filter.collect(out, std::move(entry), deep))
                return out;
        }
    }
    return out;
#endif
}

QByteArray archiveMember(const QString &archive, const QString &member, int maximumBytes) {
    if (!safeZipPath(member) || maximumBytes <= 0)
        return {};
    Zip zip(archive);
    if (!zip.open)
        return {};
    const auto index = mz_zip_reader_locate_file(&zip.reader, member.toUtf8().constData(), nullptr,
                                                MZ_ZIP_FLAG_CASE_SENSITIVE);
    mz_zip_archive_file_stat stat{};
    if (index < 0 || !mz_zip_reader_file_stat(&zip.reader, index, &stat) ||
        !stat.m_uncomp_size || stat.m_uncomp_size > static_cast<mz_uint64>(maximumBytes))
        return {};
    QByteArray bytes(static_cast<qsizetype>(stat.m_uncomp_size), Qt::Uninitialized);
    return mz_zip_reader_extract_to_mem(&zip.reader, index, bytes.data(), bytes.size(), 0) ? bytes : QByteArray{};
}

Preview preview(const Location &where, const Entry &entry) {
    Preview out;
    if (entry.directory)
        return out;
    if (!where.archive && !QFileInfo(entry.path).isFile())
        return {"Предпросмотр недоступен для этого типа объекта.", {}};
    const auto type = category(entry);
    if (type == "Фото" || type == "Графика") {
        if (entry.size > ImageLimit)
            return {"Изображение слишком велико для предпросмотра.", {}};
        if (where.archive) {
            QByteArray bytes = archiveBytes(where, entry, static_cast<int>(entry.size));
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer);
            out.image = scaledImage(reader);
        } else {
            QImageReader reader(entry.path);
            out.image = scaledImage(reader);
        }
        if (!out.image.isNull())
            return out;
    }
    if (!where.archive && QFileInfo(entry.path).suffix().compare("zip", Qt::CaseInsensitive) == 0) {
        Zip zip(entry.path);
        if (!zip.open)
            return {"Не удалось открыть ZIP.", {}};
        const auto count = mz_zip_reader_get_num_files(&zip.reader);
        for (mz_uint i = 0; i < qMin(count, 100u); ++i)
            out.text += zip.name(i) + '\n';
        if (count > 100)
            out.text += "…";
        return out;
    }
    QByteArray bytes;
    if (where.archive)
        bytes = archiveBytes(where, entry, PreviewBytes);
    else {
        QFile file(entry.path);
        if (!file.open(QIODevice::ReadOnly))
            return {file.errorString(), {}};
        bytes = file.read(PreviewBytes);
    }
    const auto encoding = QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8);
    if (encoding == QStringConverter::Utf8 && bytes.contains('\0'))
        return {"Двоичный файл", {}};
    QStringDecoder decoder(encoding);
    out.text = decoder(bytes);
    if (decoder.hasError()) {
        if (type == "Фото" || type == "Графика" || type == "Видео" || type == "Аудио")
            return {"Предпросмотр недоступен.", {}};
        auto controls = std::count_if(bytes.cbegin(), bytes.cend(),
            [](unsigned char ch) { return ch < 32 && ch != '\n' && ch != '\r' && ch != '\t'; });
        if (controls > bytes.size() / 20)
            return {"Двоичный файл", {}};
        QStringDecoder local(QStringConverter::System);
        out.text = local(bytes);
    }
    if (entry.size > PreviewBytes)
        out.text += "\n…";
    return out;
}

QString extract(const Location &where, const Entry &entry, const QString &destination) {
    const QFileInfo archive(where.path), output(destination);
    if (archive.canonicalFilePath() == output.canonicalFilePath())
        return "Выберите путь, отличный от пути архива.";
    QSaveFile file(destination);
    if (!file.open(QIODevice::WriteOnly))
        return file.errorString();
    const auto error = archiveWrite(where, entry, file);
    if (!error.isEmpty())
        return QString::fromUtf8(error);
    return file.commit() ? QString{} : file.errorString();
}

QString createZip(const QStringList &paths, const QString &destination) {
    if (paths.isEmpty())
        return "Выберите файлы или папки для архивации.";
    if (exists(destination))
        return "Имя уже занято: " + destination;
    const auto parent = QFileInfo(destination).absoluteDir();
    QTemporaryDir staging(parent.filePath(".chanda-zip-XXXXXX"));
    if (!staging.isValid())
        return staging.errorString();
    QFile output(staging.filePath("archive.zip"));
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return output.errorString();
    mz_zip_archive writer{};
    writer.m_pIO_opaque = static_cast<QIODevice *>(&output);
    writer.m_pWrite = zipWrite;
    if (!mz_zip_writer_init(&writer, 0))
        return "Не удалось создать ZIP.";
    const auto cleanup = qScopeGuard([&writer] { mz_zip_writer_end(&writer); });
    QSet<QString> added;
    for (const auto &path : paths) {
        const QFileInfo info(path);
        const auto relative = parent.relativeFilePath(info.absoluteFilePath());
        if (!safeZipPath(relative))
            return "Выбранный объект находится вне папки архива: " + path;
        const auto error = addToZip(writer, info, relative, added);
        if (!error.isEmpty())
            return error;
    }
    if (!mz_zip_writer_finalize_archive(&writer) || !output.flush())
        return "Не удалось завершить запись ZIP. Проверьте свободное место.";
    output.close();
    return output.rename(destination) ? QString{} : output.errorString();
}

QString unpackZip(const QString &archive, const QString &destination) {
    if (exists(destination))
        return "Имя уже занято: " + destination;
    Zip zip(archive);
    if (!zip.open)
        return "Не удалось открыть ZIP: " + archive;
    // Publish the directory only after every member has passed validation and CRC checks.
    QTemporaryDir staging(QFileInfo(destination).absoluteDir().filePath(".chanda-unzip-XXXXXX"));
    if (!staging.isValid())
        return staging.errorString();
    auto available = QStorageInfo(staging.path()).bytesAvailable();
    const auto count = mz_zip_reader_get_num_files(&zip.reader);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip.reader, i, &stat))
            return "Не удалось прочитать содержимое ZIP.";
        auto name = zip.name(i);
        name.replace('\\', '/');
        const bool directory = name.endsWith('/') || stat.m_is_directory;
        while (name.startsWith("./"))
            name.remove(0, 2);
        if (directory && name.isEmpty())
            continue;
        if (name.endsWith('/'))
            name.chop(1);
        const auto parts = name.split('/');
        if (!safeZipPath(name) || !std::all_of(parts.cbegin(), parts.cend(), validName) ||
            ((stat.m_external_attr >> 16) & 0170000) == 0120000)
            return "Небезопасный путь или ссылка в ZIP: " + name;
        const auto path = staging.filePath(name);
        if (!QDir().mkpath(directory ? path : QFileInfo(path).absolutePath()))
            return "Не удалось создать папку для " + name;
        if (directory)
            continue;
        if (!stat.m_is_supported)
            return "Шифрование или метод сжатия не поддерживается: " + name;
        if (available >= 0) {
            if (stat.m_uncomp_size > static_cast<mz_uint64>(available))
                return "Недостаточно места для распаковки ZIP.";
            available -= static_cast<qint64>(stat.m_uncomp_size);
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return name + " · " + file.errorString();
        if (!mz_zip_reader_extract_to_callback(&zip.reader, i, zipWrite, static_cast<QIODevice *>(&file), 0) ||
            !file.flush() || static_cast<mz_uint64>(file.pos()) != stat.m_uncomp_size)
            return "Не удалось распаковать файл: " + name;
        if (stat.m_time > 0)
            file.setFileTime(QDateTime::fromSecsSinceEpoch(stat.m_time), QFileDevice::FileModificationTime);
    }
    if (!QDir().rename(staging.path(), destination))
        return "Не удалось сохранить распакованную папку: " + destination;
    staging.setAutoRemove(false);
    return {};
}

QString collisionFree(const QString &path) {
    const QFileInfo info(path);
    const QString suffix = info.isDir() || info.suffix().isEmpty() ? QString{} : "." + info.suffix();
    const QString base = suffix.isEmpty() ? info.fileName() : info.completeBaseName();
    for (int n = 2; ; ++n) {
        const QString candidate = info.dir().filePath(base + " (" + QString::number(n) + ")" + suffix);
        if (!exists(candidate))
            return candidate;
    }
}

QString transfer(const QString &source, const QString &target, bool move, bool replace) {
    const QFileInfo input(source), output(target);
    if (!exists(source))
        return "Источник недоступен: " + source;
    const QString canonical = input.canonicalFilePath();
    const QString parent = output.dir().canonicalPath();
    if (parent.isEmpty())
        return "Папка назначения недоступна.";
    const QString resolvedTarget = QDir(parent).filePath(output.fileName());
#ifdef Q_OS_WIN
    constexpr auto compare = Qt::CaseInsensitive;
#else
    constexpr auto compare = Qt::CaseSensitive;
#endif
    const auto base = canonical.endsWith('/') ? canonical : canonical + '/';
    if (source.compare(resolvedTarget, compare) == 0 ||
        (!canonical.isEmpty() && canonical.compare(output.canonicalFilePath(), compare) == 0) ||
        (input.isDir() && !input.isSymLink() && resolvedTarget.startsWith(base, compare)))
        return "Источник совпадает с назначением или содержит его.";
    if (!replace && exists(target))
        return "Имя уже занято: " + target;
    if (move && !exists(target) && QDir().rename(source, target))
        return {};
    if (replace && (input.isDir() || input.isSymLink() || output.isDir() || output.isSymLink()))
        return "Для папки или ссылки выберите новое имя.";
    if (replace) {
        QFile in(source);
        QSaveFile out(target);
        if (!in.open(QIODevice::ReadOnly))
            return in.errorString();
        if (!out.open(QIODevice::WriteOnly))
            return out.errorString();
        while (!in.atEnd()) {
            const auto bytes = in.read(1024 * 1024);
            if (bytes.isEmpty())
                return in.errorString();
            if (out.write(bytes) != bytes.size())
                return out.errorString();
        }
        out.setPermissions(input.permissions());
        if (!out.commit())
            return out.errorString();
    } else {
        QTemporaryDir staging(QDir(parent).filePath(".listva-copy-XXXXXX"));
        if (!staging.isValid())
            return staging.errorString();
        const QString staged = staging.filePath("item");
        const QString error = copyTree(source, staged);
        if (!error.isEmpty())
            return error;
        if (exists(target) || !QDir().rename(staged, target))
            return "Не удалось сохранить копию: " + target;
    }
    if (move) {
        QFile original(source);
        if (!original.moveToTrash())
            return "Копия сохранена. Исходный объект остался на месте: " + source;
    }
    return {};
}

QString terminal(const QString &path) {
#ifdef Q_OS_WIN
    const auto command = qEnvironmentVariable("COMSPEC", "cmd.exe").toStdWString();
    const auto directory = QDir::toNativeSeparators(path).toStdWString();
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", command.c_str(), L"/D",
                                                directory.c_str(), SW_SHOWNORMAL)) > 32)
        return {};
#elif defined(Q_OS_MACOS)
    if (QProcess::startDetached("/usr/bin/open", {"-a", "Terminal", path}, path))
        return {};
#else
    for (const QString &name : {"xdg-terminal-exec", "x-terminal-emulator", "gnome-terminal", "konsole", "xterm"}) {
        const auto command = QStandardPaths::findExecutable(name);
        if (!command.isEmpty() && QProcess::startDetached(command, {}, path))
            return {};
    }
#endif
    return "Не удалось открыть терминал.";
}

} // namespace Files
