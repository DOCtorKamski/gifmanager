#ifndef THUMBNAIL_CACHE_H
#define THUMBNAIL_CACHE_H

#include <QImage>
#include <QMutex>
#include <QSize>
#include <QString>
#include <QUrl>
#include <QtGlobal>

// Persistent on-disk thumbnail cache. Entries are PNG images keyed by source
// URL, requested pixel size and the document's last-modified/size metadata so
// replaced files decode fresh thumbnails. The cache is bounded by an LRU byte
// budget and is safe to call from the thumbnail worker threads.
class ThumbnailCache
{
public:
    static constexpr qint64 DefaultMaxBytes = 128 * 1024 * 1024;

    ThumbnailCache();
    explicit ThumbnailCache(QString directory,
                            qint64 max_bytes = DefaultMaxBytes);
    ~ThumbnailCache();

    bool load(const QUrl &source, const QSize &size, qint64 last_modified_ms,
              qint64 file_size, QImage *image) const;
    bool store(const QUrl &source, const QSize &size, qint64 last_modified_ms,
               qint64 file_size, const QImage &image) const;
    void clear() const;

    static QString defaultDirectory();
    static QString filePath(const QString &directory, const QUrl &source,
                            const QSize &size, qint64 last_modified_ms,
                            qint64 file_size);

    const QString &directory() const { return directory_path; }
    qint64 maxBytes() const { return max_cache_bytes; }

private:
    void touchUnlocked(const QString &path) const;
    void pruneUnlocked(const QString &protected_path) const;

    QString directory_path;
    qint64 max_cache_bytes;
    mutable QMutex mutex;
};

#endif // THUMBNAIL_CACHE_H
