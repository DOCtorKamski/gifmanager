#include "gif_controller.h"

#include "gif_library.h"
#include "gif_storage.h"
#include "gif_storage_factory.h"

#include <QDebug>
#include <QFutureWatcher>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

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

int GifController::preparePlayback(const QUrl &url)
{
    if (!storage || url.isEmpty())
        return 0;

    const auto pending_it = playback_pending.constFind(url);
    if (pending_it != playback_pending.constEnd())
        return pending_it.value();

    const int request_id = ++playback_request_serial;
    playback_pending.insert(url, request_id);

    auto *watcher = new QFutureWatcher<QUrl>(this);
    connect(watcher, &QFutureWatcher<QUrl>::finished, this,
            [this, watcher, url, request_id] {
        const QUrl source = watcher->result();
        watcher->deleteLater();

        const auto it = playback_pending.constFind(url);
        if (it != playback_pending.constEnd() && it.value() == request_id)
            playback_pending.erase(it);

        if (source == url && url.scheme() == QLatin1String("content")) {
            qWarning() << "Could not prepare local playback copy for"
                       << url.toString();
        }
        emit playbackReady(request_id, url, source);
    });

    const std::shared_ptr<GifStorage> storage_copy = storage;
    watcher->setFuture(QtConcurrent::run(&playback_pool, [storage_copy, url] {
#ifdef Q_OS_ANDROID
        QThread::currentThread()->setPriority(QThread::LowPriority);
#endif
        return storage_copy->playbackUrl(url);
    }));
    return request_id;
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
