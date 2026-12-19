#include "playback_cache.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

PlaybackCache::PlaybackCache(qint64 max_bytes)
    : max_cache_bytes(qMax<qint64>(0, max_bytes))
{
}

PlaybackCache::~PlaybackCache()
{
    if (startup_cleanup.isValid())
        startup_cleanup.waitForFinished();
}

QString PlaybackCache::directory()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
           + QLatin1String("/playback");
}

QString PlaybackCache::filePath(const QUrl &source)
{
    const QString hex = QString::fromLatin1(
        QCryptographicHash::hash(source.toString().toUtf8(),
                                 QCryptographicHash::Sha1).toHex());
    return directory() + QLatin1Char('/') + hex + QLatin1String(".gif");
}

void PlaybackCache::ensureCleaned() const
{
    if (startup_cleanup.isValid() && !startup_cleanup.isFinished())
        startup_cleanup.waitForFinished();
}

void PlaybackCache::touchUnlocked(const QString &path) const
{
    QFile file(path);
    if (file.open(QIODevice::ReadWrite)) {
        file.setFileTime(QDateTime::currentDateTime(),
                         QFileDevice::FileModificationTime);
    }
}

void PlaybackCache::pruneUnlocked(const QString &protected_path) const
{
    QList<QFileInfo> files;
    qint64 total = 0;
    const QFileInfoList entries =
        QDir(directory()).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &info : entries) {
        if (info.suffix() != QLatin1String("gif")
            || info.fileName().contains(QLatin1String(".tmp-"))) {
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

QUrl PlaybackCache::cachedUrlUnlocked(const QUrl &source) const
{
    const QString path = filePath(source);
    if (!QFileInfo::exists(path))
        return {};
    touchUnlocked(path);
    return QUrl::fromLocalFile(path);
}

QUrl PlaybackCache::cachedUrl(const QUrl &source) const
{
    ensureCleaned();
    QMutexLocker locker(&mutex);
    return cachedUrlUnlocked(source);
}

QUrl PlaybackCache::store(const QUrl &source, const QByteArray &data)
{
    ensureCleaned();
    QMutexLocker locker(&mutex);
    const QUrl cached = cachedUrlUnlocked(source);
    if (!cached.isEmpty())
        return cached;

    if (data.isEmpty() || !QDir().mkpath(directory()))
        return {};

    const QString path = filePath(source);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()
        || !file.commit()) {
        return {};
    }
    pruneUnlocked(path);
    return QUrl::fromLocalFile(path);
}

void PlaybackCache::clearAsync()
{
    if (startup_cleanup.isValid())
        return;

    startup_cleanup = QtConcurrent::run([] {
        QThread::currentThread()->setPriority(QThread::LowPriority);
        QDir(directory()).removeRecursively();
    });
}

QString PlaybackCache::tempPath(const QUrl &source) const
{
    ensureCleaned();
    QMutexLocker locker(&mutex);
    if (!QDir().mkpath(directory()))
        return {};

    const QString path = filePath(source);
    return path.left(path.size() - 4) + QStringLiteral(".tmp-")
           + QUuid::createUuid().toString(QUuid::WithoutBraces)
           + QStringLiteral(".gif");
}

QUrl PlaybackCache::commit(const QUrl &source, const QString &temp_path)
{
    ensureCleaned();
    QMutexLocker locker(&mutex);

    const QUrl existing = cachedUrlUnlocked(source);
    if (!existing.isEmpty()) {
        QFile::remove(temp_path);
        return existing;
    }

    const QFileInfo info(temp_path);
    if (!info.isFile() || info.size() <= 0 || !QDir().mkpath(directory())) {
        QFile::remove(temp_path);
        return {};
    }

    const QString path = filePath(source);
    QFile::remove(path);
    if (!QFile::rename(temp_path, path)) {
        QFile::remove(temp_path);
        return {};
    }
    pruneUnlocked(path);
    return QUrl::fromLocalFile(path);
}

void PlaybackCache::clear() const
{
    ensureCleaned();
    QMutexLocker locker(&mutex);
    QDir(directory()).removeRecursively();
}
