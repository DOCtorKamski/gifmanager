#ifndef PLAYBACK_CACHE_H
#define PLAYBACK_CACHE_H

#include <QByteArray>
#include <QFuture>
#include <QMutex>
#include <QString>
#include <QUrl>

// Per-session cache of document bytes that QML can play as file:// URLs.
// AnimatedImage cannot open content:// documents, so the Android backend copies
// each GIF into this cache and serves the local copy. Files are named after a
// hash of the source URL, which keeps them stable for a session and distinct
// for renamed or re-created documents.
//
// The class is platform-independent so it can be unit tested on desktop; it is
// only used by the Android storage backend.
class PlaybackCache
{
public:
    static constexpr qint64 DefaultMaxCacheBytes = 64 * 1024 * 1024;

    explicit PlaybackCache(qint64 max_bytes = DefaultMaxCacheBytes);
    ~PlaybackCache();

    // Local file URL for source, or an empty URL when nothing is cached yet.
    QUrl cachedUrl(const QUrl &source) const;

    // Copies data into the cache and returns the file:// URL, or an empty URL
    // when the file cannot be written. Storing an already cached source keeps
    // the existing copy.
    QUrl store(const QUrl &source, const QByteArray &data);

    // Starts deleting leftovers from the previous session on a worker thread.
    // Accessors wait for that cleanup before touching the directory, so the UI
    // thread never stalls at startup while a large old session is removed.
    void clearAsync();

    // Unique temporary path in the cache directory for streaming a document
    // copy, followed by commit() once the copy succeeded.
    QString tempPath(const QUrl &source) const;
    QUrl commit(const QUrl &source, const QString &temp_path);

    // Removes every cached file.
    void clear() const;

    static QString directory();
    static QString filePath(const QUrl &source);

private:
    QUrl cachedUrlUnlocked(const QUrl &source) const;
    void ensureCleaned() const;
    void touchUnlocked(const QString &path) const;
    void pruneUnlocked(const QString &protected_path) const;

    mutable QMutex mutex;
    mutable QFuture<void> startup_cleanup;
    qint64 max_cache_bytes;
};

#endif // PLAYBACK_CACHE_H
