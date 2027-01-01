#pragma once

#include "core/WallpaperItem.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wayloom {

struct WorkshopRemoteItem {
    QString id;
    QString title;
    QString author;
    QString description;
    QString previewUrl;
    qint64 fileSizeBytes = 0;
    int subscriptions = 0;
    int favorited = 0;
    int starRating = 0;
    int totalVotes = 0;
    QStringList tags;
    WallpaperType type = WallpaperType::Scene;
    AgeRating ageRating = AgeRating::Everyone;

    bool isValid() const { return !id.isEmpty(); }
};

struct WorkshopQuery {
    QString searchText;
    QString sort = QStringLiteral("trend"); // trend, toprated, totaluniquesubscribers, mostrecent
    QString typeTag;                        // "", "Scene", "Video", "Web", "Application"
    QString categoryTag;                    // "", "Anime", "Game", etc.
    QString ageTag = QStringLiteral("Everyone"); // "Everyone", "Questionable", "Mature", ""
    QString resolutionTag;                  // "", "3840 x 2160", "2560 x 1440", "1920 x 1080"
    int page = 1;
};

class WorkshopApiClient : public QObject {
    Q_OBJECT

public:
    explicit WorkshopApiClient(QObject *parent = nullptr);

    void fetchBrowsePage(const WorkshopQuery &query);
    void fetchImage(const QString &url, const QString &cacheKey, bool thumbnail);
    void fetchPublishedFileRatings(const QStringList &workshopIds);
    void cancelRatingsSync();

    QPixmap cachedImage(const QString &cacheKey) const;

Q_SIGNALS:
    void pageLoaded(const QVector<wayloom::WorkshopRemoteItem> &items,
                    int currentPage,
                    int totalPages,
                    int totalCount);
    void errorOccurred(const QString &message);
    void imageLoaded(const QString &cacheKey, const QPixmap &pixmap);
    void publishedFileRatingsFetched(const QHash<QString, wayloom::AgeRating> &ratings,
                                     const QSet<QString> &checkedIds,
                                     bool complete);

private:
    void fetchNextRatingsBatch(quint64 epoch);

    QNetworkAccessManager *m_nam = nullptr;
    QNetworkReply *m_activeBrowseReply = nullptr;
    QNetworkReply *m_activeRatingsReply = nullptr;
    QHash<QString, QPixmap> m_imageCache;
    QSet<QString> m_inFlightImages;
    QStringList m_pendingRatingIds;
    int m_ratingBatchOffset = 0;
    QHash<QString, AgeRating> m_accumulatedRatings;
    QSet<QString> m_accumulatedCheckedIds;
    quint64 m_ratingSyncEpoch = 0;
};

} // namespace wayloom

Q_DECLARE_METATYPE(wayloom::WorkshopRemoteItem)
