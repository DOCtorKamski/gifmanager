#ifndef GIF_CONTROLLER_H
#define GIF_CONTROLLER_H

#include <QAbstractItemModel>
#include <QHash>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QVariantMap>

#include <atomic>
#include <memory>

class GifLibrary;
class GifStorage;
class ThumbnailProvider;

// Tracks one background playback preparation job. The GUI thread may promote
// a queued prefetch to the foreground (phase Queued -> Cancelled and resubmit)
// or drop it entirely, while the worker thread transitions Queued -> Running
// -> Finished.
struct PlaybackRequestState
{
    enum Phase { Queued, Running, Cancelled, Finished };

    std::atomic<int> phase{Queued};
};

struct PlaybackRequestEntry
{
    int id = 0;
    std::shared_ptr<PlaybackRequestState> state;
};

class GifController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *proxyModel READ proxyModel CONSTANT)
    Q_PROPERTY(bool loading READ isLoading NOTIFY loadingChanged)
    Q_PROPERTY(int progressCurrent READ progressCurrent NOTIFY progressChanged)
    Q_PROPERTY(int progressTotal READ progressTotal NOTIFY progressChanged)
    Q_PROPERTY(QUrl currentFolderUrl READ currentFolderUrl NOTIFY currentFolderChanged)
    Q_PROPERTY(bool hasFolder READ hasFolder NOTIFY currentFolderChanged)
    Q_PROPERTY(QUrl mutatingUrl READ mutatingUrl NOTIFY mutatingUrlChanged)
    Q_PROPERTY(qreal thumbnailPixelRatio READ thumbnailPixelRatio
               WRITE setThumbnailPixelRatio NOTIFY thumbnailPixelRatioChanged)

public:
    explicit GifController(ThumbnailProvider *provider, QObject *parent = nullptr);
    GifController(ThumbnailProvider *provider, std::shared_ptr<GifStorage> storage,
                  QObject *parent = nullptr);
    ~GifController() override;

    QAbstractItemModel *proxyModel() const;
    bool isLoading() const;
    int progressCurrent() const;
    int progressTotal() const;
    QUrl currentFolderUrl() const;
    bool hasFolder() const;
    QUrl mutatingUrl() const;
    qreal thumbnailPixelRatio() const;
    void setThumbnailPixelRatio(qreal ratio);

    Q_INVOKABLE QString loadFolder(const QUrl &url);
    Q_INVOKABLE QString loadFolderUrl(const QUrl &url);
    Q_INVOKABLE QString loadDefaultFolder();
    Q_INVOKABLE void setFilterQuery(const QString &query);
    Q_INVOKABLE QVariantMap neighborGif(const QUrl &url, int delta) const;
    Q_INVOKABLE void requestThumbnail(const QUrl &url, bool urgent = false);
    Q_INVOKABLE void releaseThumbnail(const QUrl &url);
    Q_INVOKABLE QString deleteFile(const QUrl &url);
    Q_INVOKABLE QString renameFile(const QUrl &url, const QString &new_base_name);
    Q_INVOKABLE QUrl playbackUrl(const QUrl &fileUrl) const;
    // Prepares a playable URL off the GUI thread (Android copies the SAF
    // document into the playback cache) and emits playbackReady when done.
    // Returns a request id so QML can match the result without comparing URL
    // strings (percent-encoding of non-ASCII names can differ across QML).
    Q_INVOKABLE int preparePlayback(const QUrl &url);
    // Background neighbor prefetch: queued at lower priority and dropped when a
    // foreground request for another GIF arrives. Returns a request id that is
    // reused if the same URL is later promoted by preparePlayback().
    Q_INVOKABLE int prefetchPlayback(const QUrl &url);
    Q_INVOKABLE void applySettings();
    Q_INVOKABLE void shutdown();

signals:
    void loadingChanged();
    void progressChanged();
    void currentFolderChanged();
    void filterCleared();
    // Forwarded from GifLibrary when the current folder cannot be listed.
    void loadFailed(const QString &message);
    void fileAboutToChange(const QUrl &url);
    void mutatingUrlChanged();
    void thumbnailPixelRatioChanged();
    void playbackReady(int requestId, const QUrl &url, const QUrl &source);

private:
    void beginFileMutation(const QUrl &url);
    void finishFileMutation();
    void setMutatingUrl(const QUrl &url);
    int startPlaybackRequest(const QUrl &url, bool foreground);
    void submitPlaybackJob(
        const QUrl &url, int request_id, bool foreground,
        const std::shared_ptr<PlaybackRequestState> &state);
    void finishPlaybackRequest(
        int request_id, const QUrl &url, const QUrl &source,
        const std::shared_ptr<PlaybackRequestState> &state);
    void cancelQueuedPlaybackRequests(const QUrl &keep_url);

    std::shared_ptr<GifStorage> storage;
    GifLibrary *library = nullptr;
    QUrl mutating_url;
    QThreadPool playback_pool;
    QHash<QUrl, PlaybackRequestEntry> playback_pending;
    int playback_request_serial = 0;
};

#endif // GIF_CONTROLLER_H
