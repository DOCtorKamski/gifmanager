#include "thumbnail_cache.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace {

QString cacheKey(const QUrl &source, const QSize &size, qint64 last_modified_ms,
                 qint64 file_size)
{
    QString key = QStringLiteral("gif-thumbnail-v1\n");
    key += source.toString();
    key += QLatin1Char('\n');
    key += QString::number(size.width());
    key += QLatin1Char('x');
    key += QString::number(size.height());
    key += QLatin1Char('\n');
    key += QString::number(last_modified_ms);
    key += QLatin1Char('\n');
    key += QString::number(file_size);
    return key;
}

} // namespace

ThumbnailCache::ThumbnailCache()
    : ThumbnailCache(defaultDirectory(), DefaultMaxBytes)
{
}

ThumbnailCache::ThumbnailCache(QString directory, qint64 max_bytes)
    : directory_path(std::move(directory))
    , max_cache_bytes(qMax<qint64>(0, max_bytes))
{
}

ThumbnailCache::~ThumbnailCache() = default;

QString ThumbnailCache::defaultDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
           + QLatin1String("/thumbnails");
}

QString ThumbnailCache::filePath(const QString &directory, const QUrl &source,
                                 const QSize &size, qint64 last_modified_ms,
                                 qint64 file_size)
{
    const QByteArray hash = QCryptographicHash::hash(
        cacheKey(source, size, last_modified_ms, file_size).toUtf8(),
        QCryptographicHash::Sha1);
    return QDir(directory).filePath(
        QString::fromLatin1(hash.toHex()) + QLatin1String(".png"));
}

void ThumbnailCache::touchUnlocked(const QString &path) const
{
    QFile file(path);
    if (file.open(QIODevice::ReadWrite)) {
        file.setFileTime(QDateTime::currentDateTime(),
                         QFileDevice::FileModificationTime);
    }
}

void ThumbnailCache::pruneUnlocked(const QString &protected_path) const
{
    QList<QFileInfo> files;
    qint64 total = 0;
    const QFileInfoList entries =
        QDir(directory_path).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &info : entries) {
        if (info.suffix().compare(QLatin1String("png"), Qt::CaseInsensitive)
            != 0) {
            continue;
        }
        files.append(info);
        total += info.size();
    }
    if (total <= max_cache_bytes)
        return;

    std::sort(files.begin(), files.end(), [](const QFileInfo &a,
                                             const QFileInfo &b) {
        const QDateTime aTime = a.lastModified();
        const QDateTime bTime = b.lastModified();
        if (aTime != bTime)
            return aTime < bTime;
        return a.fileName() < b.fileName();
    });

    for (const QFileInfo &info : files) {
        if (total <= max_cache_bytes)
            break;
        if (info.absoluteFilePath() == protected_path)
            continue;
        if (QFile::remove(info.absoluteFilePath()))
            total -= info.size();
    }
}

bool ThumbnailCache::load(const QUrl &source, const QSize &size,
                          qint64 last_modified_ms, qint64 file_size,
                          QImage *image) const
{
    if (!image || directory_path.isEmpty())
        return false;

    QMutexLocker locker(&mutex);
    const QString path =
        filePath(directory_path, source, size, last_modified_ms, file_size);
    if (!QFileInfo::exists(path))
        return false;

    QImage decoded;
    if (!decoded.load(path, "PNG") || decoded.isNull()) {
        // Do not let a corrupt entry keep masking a fresh decode forever.
        QFile::remove(path);
        return false;
    }

    touchUnlocked(path);
    *image = decoded;
    return true;
}

bool ThumbnailCache::store(const QUrl &source, const QSize &size,
                           qint64 last_modified_ms, qint64 file_size,
                           const QImage &image) const
{
    if (image.isNull() || directory_path.isEmpty()
        || max_cache_bytes <= 0) {
        return false;
    }

    QByteArray data;
    QBuffer buffer(&data);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return false;
    if (data.isEmpty() || data.size() > max_cache_bytes)
        return false;

    QMutexLocker locker(&mutex);
    if (!QDir().mkpath(directory_path))
        return false;

    const QString path =
        filePath(directory_path, source, size, last_modified_ms, file_size);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()
        || !file.commit()) {
        return false;
    }
    pruneUnlocked(path);
    return true;
}

void ThumbnailCache::clear() const
{
    if (directory_path.isEmpty())
        return;
    QMutexLocker locker(&mutex);
    QDir(directory_path).removeRecursively();
}
