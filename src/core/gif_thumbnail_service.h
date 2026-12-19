#ifndef GIF_THUMBNAIL_SERVICE_H
#define GIF_THUMBNAIL_SERVICE_H

#include "gif_storage.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QSize>
#include <QThreadPool>
#include <QUrl>

#include <atomic>
#include <memory>

// Tracks one thumbnail request. The phase is changed from the GUI thread while
// the pool thread runs the job, so cancellation and urgency upgrades never
// result in a duplicate decode.
struct ThumbnailRequestState
{
    enum Phase { Queued, Running, Cancelled };

    std::atomic<int> phase{Queued};
    std::atomic_bool urgent{false};
    qint64 last_modified_ms = 0;
    qint64 file_size = 0;
};

class ThumbnailCache;

// Loads grid thumbnails on demand. The grid requests only the cells that are
// currently visible, so opening a large folder no longer decodes every GIF
// before the view becomes usable. Requests are deduplicated, visible cells can
// jump ahead of prefetched ones, and released cells drop their pending work.
class GifThumbnailService : public QObject
{
    Q_OBJECT
public:
    explicit GifThumbnailService(std::shared_ptr<GifStorage> storage,
                                 QObject *parent = nullptr);
    ~GifThumbnailService() override;

    void setThumbnailSize(const QSize &size);
    // Device pixel ratio applied to the logical thumbnail size. The decoded
    // image is capped to a maximum dimension so HiDPI phones get sharp cells
    // without allocating huge bitmaps.
    void setPixelRatio(qreal ratio);
    qreal pixelRatio() const { return pixel_ratio; }
    void setPersistentCache(std::shared_ptr<ThumbnailCache> cache);
    void request(const QUrl &url, bool urgent = false,
                 qint64 last_modified_ms = 0, qint64 file_size = 0);
    void release(const QUrl &url);
    void clear();

signals:
    void thumbnailReady(const QUrl &url, const QImage &image);

private:
    QSize requestSize() const;
    void startRequest(const QUrl &url, quint64 generation, bool urgent,
                      qint64 last_modified_ms, qint64 file_size);
    void finishRequest(const QUrl &url, quint64 generation,
                       const std::shared_ptr<ThumbnailRequestState> &state,
                       const QImage &image);
    bool takeCached(const QUrl &url, QImage *image);
    void insertCache(const QUrl &url, const QImage &image);
    void clearCache();

    std::shared_ptr<GifStorage> storage;
    std::shared_ptr<ThumbnailCache> persistent_cache;
    QSize thumbnail_size;
    qreal pixel_ratio = 1.0;
    QHash<QUrl, std::shared_ptr<ThumbnailRequestState>> pending;
    // Bounded LRU of decoded thumbnails so scrolling back into released
    // delegates does not hit SAF again.
    QHash<QUrl, QImage> cache;
    QList<QUrl> cache_order;
    qsizetype cache_bytes = 0;
    quint64 generation = 0;
    QThreadPool pool;
};

#endif // GIF_THUMBNAIL_SERVICE_H
