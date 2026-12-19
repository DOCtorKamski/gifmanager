#include "gif_thumbnail_service.h"
#include "thumbnail_cache.h"

#include <QMetaObject>
#include <QThread>
#include <QRunnable>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace {

constexpr int MAX_LAZY_THUMBNAIL_THREADS = 4;
// Phones already have enough parallel workers for the visible grid; running
// the full desktop count only adds SAF contention and heat.
constexpr int MAX_ANDROID_THUMBNAIL_THREADS = 3;
// Long side of the decoded thumbnail. Sharp enough for a HiDPI grid cell,
// small enough to keep memory and decode time bounded on phones.
constexpr int MAX_THUMBNAIL_DIMENSION = 512;
#ifdef Q_OS_ANDROID
constexpr qsizetype MAX_THUMBNAIL_CACHE_BYTES = 16 * 1024 * 1024;
#else
constexpr qsizetype MAX_THUMBNAIL_CACHE_BYTES = 32 * 1024 * 1024;
#endif

QImage makeLazyThumbnail(const QImage &image, const QSize &size)
{
    if (image.isNull()) {
        QImage placeholder(size, QImage::Format_RGB32);
        placeholder.fill(Qt::gray);
        return placeholder;
    }

    return image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

class ThumbnailJob : public QRunnable
{
public:
    ThumbnailJob(std::shared_ptr<GifStorage> storage,
                 std::shared_ptr<ThumbnailCache> cache, QUrl url, QSize size,
                 qint64 last_modified_ms, qint64 file_size,
                 std::shared_ptr<ThumbnailRequestState> state,
                 std::function<void(QImage)> deliver_)
        : storage(std::move(storage))
        , cache(std::move(cache))
        , url(std::move(url))
        , size(size)
        , last_modified_ms(last_modified_ms)
        , file_size(file_size)
        , state(std::move(state))
        , deliver(std::move(deliver_))
    {
    }

    void run() override
    {
#ifdef Q_OS_ANDROID
        // Keep thumbnail decoding below the UI thread so scrolling and touch
        // handling stay responsive on slower devices.
        QThread::currentThread()->setPriority(QThread::LowPriority);
#endif
        int expected = ThumbnailRequestState::Queued;
        if (!state->phase.compare_exchange_strong(
                expected, ThumbnailRequestState::Running)) {
            return;
        }

        QImage image;
        bool loaded_from_disk = false;
        if (cache) {
            loaded_from_disk = cache->load(url, size, last_modified_ms,
                                           file_size, &image);
        }
        if (!loaded_from_disk) {
            const QImage source = storage->readThumbnail(url, size);
            image = makeLazyThumbnail(source, size);
            // Missing/broken files become cached placeholders in memory only;
            // writing them to disk would hide a file that appears later.
            if (cache && !source.isNull()) {
                cache->store(url, size, last_modified_ms, file_size, image);
            }
        }

        // release()/clear() may have cancelled the request while the worker
        // was decoding; its result must not reach the model.
        if (state->phase.load() == ThumbnailRequestState::Cancelled)
            return;

        deliver(image);
    }

private:
    std::shared_ptr<GifStorage> storage;
    std::shared_ptr<ThumbnailCache> cache;
    QUrl url;
    QSize size;
    qint64 last_modified_ms;
    qint64 file_size;
    std::shared_ptr<ThumbnailRequestState> state;
    std::function<void(QImage)> deliver;
};

} // namespace

GifThumbnailService::GifThumbnailService(std::shared_ptr<GifStorage> storage_,
                                         QObject *parent)
    : QObject(parent)
    , storage(std::move(storage_))
{
    const int ideal = QThread::idealThreadCount();
#ifdef Q_OS_ANDROID
    pool.setMaxThreadCount(std::max(
        1, std::min(MAX_ANDROID_THUMBNAIL_THREADS, std::max(1, ideal / 2))));
#else
    pool.setMaxThreadCount(
        std::max(1, std::min(MAX_LAZY_THUMBNAIL_THREADS, ideal)));
#endif
}

GifThumbnailService::~GifThumbnailService()
{
    clear();
    // Jobs capture this service in their delivery callback; make sure no
    // worker can invoke it after the destructor body finishes.
    pool.clear();
    pool.waitForDone();
}

void GifThumbnailService::setThumbnailSize(const QSize &size)
{
    if (thumbnail_size == size)
        return;

    thumbnail_size = size;
    clear();
}

void GifThumbnailService::setPixelRatio(qreal ratio)
{
    ratio = std::max<qreal>(1.0, ratio);
    if (qFuzzyCompare(pixel_ratio, ratio))
        return;

    pixel_ratio = ratio;
    clear();
}

void GifThumbnailService::setPersistentCache(
    std::shared_ptr<ThumbnailCache> cache)
{
    persistent_cache = std::move(cache);
}

QSize GifThumbnailService::requestSize() const
{
    QSize size(std::max(1, qRound(thumbnail_size.width() * pixel_ratio)),
               std::max(1, qRound(thumbnail_size.height() * pixel_ratio)));
    const int longest = std::max(size.width(), size.height());
    if (longest > MAX_THUMBNAIL_DIMENSION) {
        const qreal factor = qreal(MAX_THUMBNAIL_DIMENSION) / longest;
        size.setWidth(std::max(1, qRound(size.width() * factor)));
        size.setHeight(std::max(1, qRound(size.height() * factor)));
    }
    return size;
}

void GifThumbnailService::request(const QUrl &url, bool urgent,
                                  qint64 last_modified_ms, qint64 file_size)
{
    if (!storage || url.isEmpty() || !thumbnail_size.isValid())
        return;

    const auto it = pending.find(url);
    if (it != pending.end()) {
        const std::shared_ptr<ThumbnailRequestState> &state = it.value();
        if (!urgent || state->urgent.load())
            return;

        const qint64 existing_modified = state->last_modified_ms;
        const qint64 existing_size = state->file_size;
        state->urgent.store(true);

        // A queued prefetch can still be replaced with a higher-priority job
        // without decoding twice. If a worker already picked it up, let the
        // existing decode finish instead of starting a second one.
        int expected = ThumbnailRequestState::Queued;
        if (!state->phase.compare_exchange_strong(
                expected, ThumbnailRequestState::Cancelled)) {
            return;
        }
        startRequest(url, generation, true, existing_modified, existing_size);
        return;
    }

    startRequest(url, generation, urgent, last_modified_ms, file_size);
}

void GifThumbnailService::release(const QUrl &url)
{
    auto it = pending.find(url);
    if (it == pending.end())
        return;

    const std::shared_ptr<ThumbnailRequestState> &state = it.value();
    state->phase.store(ThumbnailRequestState::Cancelled);
    pending.erase(it);
}

void GifThumbnailService::clear()
{
    ++generation;
    for (const std::shared_ptr<ThumbnailRequestState> &state : pending)
        state->phase.store(ThumbnailRequestState::Cancelled);
    pending.clear();
    clearCache();
}

void GifThumbnailService::clearCache()
{
    cache.clear();
    cache_order.clear();
    cache_bytes = 0;
}

bool GifThumbnailService::takeCached(const QUrl &url, QImage *image)
{
    const auto it = cache.find(url);
    if (it == cache.end())
        return false;

    *image = it.value();
    cache_order.removeOne(url);
    cache_order.append(url);
    return true;
}

void GifThumbnailService::insertCache(const QUrl &url, const QImage &image)
{
    if (image.isNull())
        return;

    const auto existing = cache.find(url);
    if (existing != cache.end()) {
        cache_bytes -= existing.value().sizeInBytes();
        cache.erase(existing);
        cache_order.removeOne(url);
    }

    const qsizetype bytes = image.sizeInBytes();
    if (bytes > MAX_THUMBNAIL_CACHE_BYTES)
        return;

    cache.insert(url, image);
    cache_order.append(url);
    cache_bytes += bytes;

    while (cache_bytes > MAX_THUMBNAIL_CACHE_BYTES && !cache_order.isEmpty()) {
        const QUrl oldest = cache_order.takeFirst();
        const auto old_it = cache.find(oldest);
        if (old_it == cache.end())
            continue;
        cache_bytes -= old_it.value().sizeInBytes();
        cache.erase(old_it);
    }
}

void GifThumbnailService::startRequest(const QUrl &url,
                                       quint64 request_generation, bool urgent,
                                       qint64 last_modified_ms,
                                       qint64 file_size)
{
    auto state = std::make_shared<ThumbnailRequestState>();
    state->urgent.store(urgent);
    state->last_modified_ms = last_modified_ms;
    state->file_size = file_size;
    pending.insert(url, state);

    QImage cached;
    if (takeCached(url, &cached)) {
        // Keep the asynchronous contract of request(): deliver on the next
        // event-loop turn so callers are never re-entered from here.
        QMetaObject::invokeMethod(
            this,
            [this, url, request_generation, state, cached] {
                finishRequest(url, request_generation, state, cached);
            },
            Qt::QueuedConnection);
        return;
    }

    const std::shared_ptr<GifStorage> storage_copy = storage;
    const std::shared_ptr<ThumbnailCache> cache_copy = persistent_cache;
    const QSize size = requestSize();
    auto *job = new ThumbnailJob(
        storage_copy, cache_copy, url, size, last_modified_ms, file_size, state,
        [this, url, request_generation, state](const QImage &image) {
            QMetaObject::invokeMethod(
                this,
                [this, url, request_generation, state, image] {
                    finishRequest(url, request_generation, state, image);
                },
                Qt::QueuedConnection);
        });

    // Visible cells run before the next screen's prefetch jobs. The pool
    // executes higher numeric priorities first.
    pool.start(job, urgent ? 1 : 0);
}

void GifThumbnailService::finishRequest(
    const QUrl &url, quint64 request_generation,
    const std::shared_ptr<ThumbnailRequestState> &state, const QImage &image)
{
    // A reload or thumbnail-size change invalidates requests that were started
    // before it; their results must not overwrite the new model.
    if (request_generation != generation)
        return;

    auto it = pending.find(url);
    if (it == pending.end() || it.value() != state)
        return;

    pending.erase(it);
    if (state->phase.load() == ThumbnailRequestState::Cancelled)
        return;

    insertCache(url, image);
    emit thumbnailReady(url, image);
}
