#include "gif_controller.h"

#include "gif_library.h"
#include "gif_storage.h"
#include "gif_storage_factory.h"

#include <QDebug>
#include <QMetaObject>
#include <QRunnable>
#include <QThread>

#include <functional>
#include <utility>

namespace {

class PlaybackJob : public QRunnable
{
public:
    PlaybackJob(std::shared_ptr<GifStorage> storage, QUrl url,
                std::shared_ptr<PlaybackRequestState> state,
                std::function<void(const QUrl &)> deliver_)
        : storage(std::move(storage))
        , url(std::move(url))
        , state(std::move(state))
        , deliver(std::move(deliver_))
    {
    }

    void run() override
    {
#ifdef Q_OS_ANDROID
        QThread::currentThread()->setPriority(QThread::LowPriority);
#endif
        int expected = PlaybackRequestState::Queued;
        if (!state->phase.compare_exchange_strong(
                expected, PlaybackRequestState::Running)) {
            return;
        }

        const QUrl source = storage->playbackUrl(url);

        expected = PlaybackRequestState::Running;
        if (!state->phase.compare_exchange_strong(
                expected, PlaybackRequestState::Finished)) {
            return;
        }
        deliver(source);
    }

private:
    std::shared_ptr<GifStorage> storage;
    QUrl url;
    std::shared_ptr<PlaybackRequestState> state;
    std::function<void(const QUrl &)> deliver;
};

} // namespace

GifController::GifController(ThumbnailProvider *provider, QObject *parent)
    : GifController(provider, createPlatformGifStorage(), parent)
{
}

GifController::GifController(ThumbnailProvider *provider,
                             std::shared_ptr<GifStorage> storage_,
                             QObject *parent)
    : QObject(parent)
    , storage(std::move(storage_))
    , library(new GifLibrary(provider, storage, this))
{
    // One copy at a time: opening several large GIFs in a row should not make
    // the SAF reads and cache writes compete with each other.
    playback_pool.setMaxThreadCount(1);

    connect(library, &GifLibrary::loadingChanged,
            this, &GifController::loadingChanged);
    connect(library, &GifLibrary::progressChanged,
            this, &GifController::progressChanged);
    connect(library, &GifLibrary::currentFolderChanged,
            this, &GifController::currentFolderChanged);
    connect(library, &GifLibrary::filterCleared,
            this, &GifController::filterCleared);
    connect(library, &GifLibrary::loadFailed,
            this, &GifController::loadFailed);
}

GifController::~GifController()
{
    shutdown();
    // Do not let a playback worker post or deliver through this instance while
    // members are being destroyed.
    playback_pool.clear();
    playback_pool.waitForDone();
}

QAbstractItemModel *GifController::proxyModel() const
{
    return library->proxyModel();
}

bool GifController::isLoading() const
{
    return library->isLoading();
}

int GifController::progressCurrent() const
{
    return library->progressCurrent();
}

int GifController::progressTotal() const
{
    return library->progressTotal();
}

QUrl GifController::currentFolderUrl() const
{
    return library->currentFolderUrl();
}

bool GifController::hasFolder() const
{
    return !library->currentFolderUrl().isEmpty();
}

QUrl GifController::mutatingUrl() const
{
    return mutating_url;
}

qreal GifController::thumbnailPixelRatio() const
{
    return library->thumbnailPixelRatio();
}

void GifController::setThumbnailPixelRatio(qreal ratio)
{
    const qreal previous = library->thumbnailPixelRatio();
    library->setThumbnailPixelRatio(ratio);
    if (!qFuzzyCompare(previous, library->thumbnailPixelRatio()))
        emit thumbnailPixelRatioChanged();
}

QString GifController::loadFolder(const QUrl &url)
{
    return library->loadFolder(url);
}

QString GifController::loadFolderUrl(const QUrl &url)
{
    return library->loadFolderUrl(url);
}

QString GifController::loadDefaultFolder()
{
    return library->loadDefaultFolder();
}

void GifController::setFilterQuery(const QString &query)
{
    library->setFilterQuery(query);
}

QVariantMap GifController::neighborGif(const QUrl &url, int delta) const
{
    return library->neighborGif(url, delta);
}

void GifController::requestThumbnail(const QUrl &url, bool urgent)
{
    library->requestThumbnail(url, urgent);
}

void GifController::releaseThumbnail(const QUrl &url)
{
    library->releaseThumbnail(url);
}

QString GifController::deleteFile(const QUrl &url)
{
    const QString error = storage->validateFile(url);
    if (!error.isEmpty())
        return error;

    beginFileMutation(url);

    const QString operation_error = storage->removeFile(url);
    finishFileMutation();
    return operation_error;
}

QString GifController::renameFile(const QUrl &url, const QString &new_base_name)
{
    const QString error = storage->validateFile(url);
    if (!error.isEmpty())
        return error;

    const GifStorage::RenamePlan plan = storage->planRename(url, new_base_name);
    if (!plan.error.isEmpty())
        return plan.error;
    if (!plan.changed)
        return {};

    beginFileMutation(url);

    const QString operation_error =
        storage->renameFile(url, plan.new_display_name);
    finishFileMutation();
    return operation_error;
}

QUrl GifController::playbackUrl(const QUrl &fileUrl) const
{
    return storage ? storage->playbackUrl(fileUrl) : fileUrl;
}

void GifController::cancelQueuedPlaybackRequests(const QUrl &keep_url)
{
    for (auto it = playback_pending.begin(); it != playback_pending.end();) {
        if (it.key() == keep_url) {
            ++it;
            continue;
        }

        const PlaybackRequestEntry &entry = it.value();
        if (entry.state->phase.load() != PlaybackRequestState::Queued) {
            ++it;
            continue;
        }

        int expected = PlaybackRequestState::Queued;
        if (entry.state->phase.compare_exchange_strong(
                expected, PlaybackRequestState::Cancelled)) {
            it = playback_pending.erase(it);
        } else {
            ++it;
        }
    }
}

int GifController::preparePlayback(const QUrl &url)
{
    if (!storage || url.isEmpty())
        return 0;

    // The viewer only displays one GIF at a time: drop older queued work so a
    // swipe never waits behind stale prefetches.
    cancelQueuedPlaybackRequests(url);

    const auto found = playback_pending.find(url);
    if (found != playback_pending.end()) {
        PlaybackRequestEntry &entry = found.value();
        if (entry.state->phase.load() == PlaybackRequestState::Queued) {
            int expected = PlaybackRequestState::Queued;
            if (entry.state->phase.compare_exchange_strong(
                    expected, PlaybackRequestState::Cancelled)) {
                auto state = std::make_shared<PlaybackRequestState>();
                entry.state = state;
                submitPlaybackJob(url, entry.id, true, state);
            }
        }
        return entry.id;
    }

    return startPlaybackRequest(url, true);
}

int GifController::prefetchPlayback(const QUrl &url)
{
    if (!storage || url.isEmpty())
        return 0;

    const auto found = playback_pending.constFind(url);
    if (found != playback_pending.constEnd())
        return found.value().id;

    return startPlaybackRequest(url, false);
}

int GifController::startPlaybackRequest(const QUrl &url, bool foreground)
{
    const int request_id = ++playback_request_serial;
    auto state = std::make_shared<PlaybackRequestState>();

    PlaybackRequestEntry entry;
    entry.id = request_id;
    entry.state = state;
    playback_pending.insert(url, entry);

    submitPlaybackJob(url, request_id, foreground, state);
    return request_id;
}

void GifController::submitPlaybackJob(
    const QUrl &url, int request_id, bool foreground,
    const std::shared_ptr<PlaybackRequestState> &state)
{
    const std::shared_ptr<GifStorage> storage_copy = storage;
    auto *job = new PlaybackJob(
        storage_copy, url, state,
        [this, url, request_id, state](const QUrl &source) {
            QMetaObject::invokeMethod(
                this,
                [this, url, request_id, state, source] {
                    finishPlaybackRequest(request_id, url, source, state);
                },
                Qt::QueuedConnection);
        });

    // Active GIF playback prep jumps ahead of queued neighbor prefetches.
    playback_pool.start(job, foreground ? 1 : 0);
}

void GifController::finishPlaybackRequest(
    int request_id, const QUrl &url, const QUrl &source,
    const std::shared_ptr<PlaybackRequestState> &state)
{
    const auto found = playback_pending.find(url);
    if (found == playback_pending.end() || found.value().id != request_id
        || found.value().state != state) {
        return;
    }
    playback_pending.erase(found);

    if (source == url && url.scheme() == QLatin1String("content"))
        qWarning() << "Could not prepare local playback copy for"
                   << url.toString();
    emit playbackReady(request_id, url, source);
}

void GifController::beginFileMutation(const QUrl &url)
{
    setMutatingUrl(url);
    emit fileAboutToChange(url);

    library->stopLoading();
    library->removeModelEntry(url);
}

void GifController::finishFileMutation()
{
    setMutatingUrl(QUrl());
    library->reloadCurrentFolder();
}

void GifController::applySettings()
{
    library->applySettings();
}

void GifController::shutdown()
{
    library->shutdown();
}

void GifController::setMutatingUrl(const QUrl &url)
{
    if (mutating_url == url)
        return;

    mutating_url = url;
    emit mutatingUrlChanged();
}
