#include "gif_thumbnail_service.h"

#include <QMetaObject>
#include <QThread>
#include <QRunnable>

#include <algorithm>
#include <functional>
#include <utility>

namespace {

constexpr int MAX_LAZY_THUMBNAIL_THREADS = 4;
// Phones already have enough parallel workers for the visible grid; running
// the full desktop count only adds SAF contention and heat.
constexpr int MAX_ANDROID_THUMBNAIL_THREADS = 3;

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
    ThumbnailJob(std::shared_ptr<GifStorage> storage, QUrl url, QSize size,
                 std::shared_ptr<ThumbnailRequestState> state,
                 std::function<void(QImage)> deliver_)
        : storage(std::move(storage))
        , url(std::move(url))
        , size(size)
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

        const QImage image =
            makeLazyThumbnail(storage->readThumbnail(url, size), size);

        // release()/clear() may have cancelled the request while the worker
        // was decoding; its result must not reach the model.
        if (state->phase.load() == ThumbnailRequestState::Cancelled)
            return;

        deliver(image);
    }

private:
    std::shared_ptr<GifStorage> storage;
    QUrl url;
    QSize size;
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

void GifThumbnailService::request(const QUrl &url, bool urgent)
{
    if (!storage || url.isEmpty() || !thumbnail_size.isValid())
        return;

    const auto it = pending.find(url);
    if (it != pending.end()) {
        const std::shared_ptr<ThumbnailRequestState> &state = it.value();
        if (!urgent || state->urgent.load())
            return;

        state->urgent.store(true);

        // A queued prefetch can still be replaced with a higher-priority job
        // without decoding twice. If a worker already picked it up, let the
        // existing decode finish instead of starting a second one.
        int expected = ThumbnailRequestState::Queued;
        if (!state->phase.compare_exchange_strong(
                expected, ThumbnailRequestState::Cancelled)) {
            return;
        }
        startRequest(url, generation, true);
        return;
    }

    startRequest(url, generation, urgent);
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
}

void GifThumbnailService::startRequest(const QUrl &url, quint64 request_generation,
                                       bool urgent)
{
    auto state = std::make_shared<ThumbnailRequestState>();
    state->urgent.store(urgent);
    pending.insert(url, state);

    const std::shared_ptr<GifStorage> storage_copy = storage;
    const QSize size = thumbnail_size;
    auto *job = new ThumbnailJob(
        storage_copy, url, size, state,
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

    emit thumbnailReady(url, image);
}
