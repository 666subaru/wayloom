#include "WorkshopApiClient.h"
#include "I18n.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QUrl>
#include <QUrlQuery>

namespace wayloom {

WorkshopApiClient::WorkshopApiClient(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this)) {
}

QPixmap WorkshopApiClient::cachedImage(const QString &cacheKey) const {
    return m_imageCache.value(cacheKey);
}

void WorkshopApiClient::fetchBrowsePage(const WorkshopQuery &query) {
    static bool sslChecked = false;
    if (!sslChecked) {
        sslChecked = true;
        QSslConfiguration sslCfg = QSslConfiguration::defaultConfiguration();
        QList<QSslCertificate> certs = sslCfg.caCertificates();
        const QStringList caPaths = {
            qEnvironmentVariable("SSL_CERT_FILE"),
            QStringLiteral("/etc/ssl/certs/ca-certificates.crt"),
            QStringLiteral("/etc/ca-certificates/extracted/tls-ca-bundle.pem"),
            QStringLiteral("/etc/ssl/cert.pem")
        };
        for (const QString &p : caPaths) {
            if (!p.isEmpty() && QFileInfo::exists(p)) {
                const auto loaded = QSslCertificate::fromPath(p, QSsl::Pem);
                if (!loaded.isEmpty()) {
                    certs.append(loaded);
                    sslCfg.setCaCertificates(certs);
                    QSslConfiguration::setDefaultConfiguration(sslCfg);
                    break;
                }
            }
        }
    }

    if (m_activeBrowseReply) {
        m_activeBrowseReply->abort();
        m_activeBrowseReply->deleteLater();
        m_activeBrowseReply = nullptr;
    }

    QUrl url(QStringLiteral("https://steamcommunity.com/workshop/browse/"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("appid"), QStringLiteral("431960"));
    q.addQueryItem(QStringLiteral("section"), QStringLiteral("readytouseitems"));
    q.addQueryItem(QStringLiteral("p"), QString::number(qMax(1, query.page)));
    q.addQueryItem(QStringLiteral("numperpage"), QStringLiteral("30"));

    if (!query.searchText.trimmed().isEmpty()) {
        q.addQueryItem(QStringLiteral("searchtext"), query.searchText.trimmed());
        q.addQueryItem(QStringLiteral("browsesort"),
                       query.sort == QLatin1String("trend") ? QStringLiteral("textsearch") : query.sort);
    } else {
        q.addQueryItem(QStringLiteral("browsesort"), query.sort);
        if (query.sort == QLatin1String("trend")) {
            q.addQueryItem(QStringLiteral("days"), QStringLiteral("7"));
        }
    }

    auto addTag = [&](const QString &tag) {
        if (!tag.trimmed().isEmpty()) {
            q.addQueryItem(QStringLiteral("requiredtags[]"), tag.trimmed());
        }
    };
    addTag(query.typeTag);
    addTag(query.categoryTag);
    addTag(query.ageTag);
    addTag(query.resolutionTag);

    url.setQuery(q);

    QNetworkRequest req(url);
    const QString ver = QCoreApplication::applicationVersion().isEmpty()
                            ? QStringLiteral("0.4.0")
                            : QCoreApplication::applicationVersion();
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Wayloom/%1").arg(ver));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);

    m_activeBrowseReply = m_nam->get(req);
    QNetworkReply *reply = m_activeBrowseReply;

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply == m_activeBrowseReply) {
            m_activeBrowseReply = nullptr;
        }
        reply->deleteLater();

        if (reply->error() == QNetworkReply::OperationCanceledError) {
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            Q_EMIT errorOccurred(L("ws.err_network").arg(reply->errorString()));
            return;
        }

        const QString html = QString::fromUtf8(reply->readAll());
        static const QRegularExpression ssrRe(
            QStringLiteral(R"re(id="valve-ssr-data"[^>]*>(.*?)</script>)re"),
            QRegularExpression::DotMatchesEverythingOption);
        const auto m = ssrRe.match(html);
        if (!m.hasMatch()) {
            Q_EMIT errorOccurred(L("ws.err_parse"));
            return;
        }

        const QJsonDocument ssrDoc = QJsonDocument::fromJson(m.captured(1).toUtf8());
        const QString queryDataStr = ssrDoc.object()
                                         .value(QStringLiteral("renderContext")).toObject()
                                         .value(QStringLiteral("queryData")).toString();
        const QJsonDocument qdDoc = QJsonDocument::fromJson(queryDataStr.toUtf8());
        const QJsonArray queries = qdDoc.object().value(QStringLiteral("queries")).toArray();

        QJsonObject browseData;
        for (const QJsonValue &qv : queries) {
            const QJsonObject qo = qv.toObject();
            const QJsonArray qk = qo.value(QStringLiteral("queryKey")).toArray();
            if (!qk.isEmpty() && qk.first().toString() == QLatin1String("workshop_browse")) {
                browseData = qo.value(QStringLiteral("state")).toObject()
                                 .value(QStringLiteral("data")).toObject();
                break;
            }
        }

        if (browseData.isEmpty()) {
            Q_EMIT errorOccurred(L("ws.err_empty_data"));
            return;
        }

        // Build steamid -> persona_name map
        QHash<QString, QString> creatorNames;
        for (const QJsonValue &cv : browseData.value(QStringLiteral("creator_player_link_details")).toArray()) {
            const QJsonObject pub = cv.toObject().value(QStringLiteral("public_data")).toObject();
            const QString sid = pub.value(QStringLiteral("steamid")).toString();
            const QString name = pub.value(QStringLiteral("persona_name")).toString();
            if (!sid.isEmpty() && !name.isEmpty()) {
                creatorNames.insert(sid, name);
            }
        }

        QVector<WorkshopRemoteItem> items;
        const QJsonArray results = browseData.value(QStringLiteral("results")).toArray();
        items.reserve(results.size());

        static const QRegularExpression digitsOnlyRe(QStringLiteral("^[0-9]+$"));
        for (const QJsonValue &rv : results) {
            const QJsonObject o = rv.toObject();
            WorkshopRemoteItem it;
            const QJsonValue rawId = o.value(QStringLiteral("publishedfileid"));
            if (rawId.isString()) {
                it.id = rawId.toString().trimmed();
            } else if (rawId.isDouble()) {
                const qint64 numId = rawId.toInteger(-1);
                if (numId > 0) {
                    it.id = QString::number(numId);
                }
            }
            if (!digitsOnlyRe.match(it.id).hasMatch()) {
                continue;
            }
            it.title = o.value(QStringLiteral("title")).toString().trimmed();
            it.description = o.value(QStringLiteral("short_description")).toString().trimmed();
            it.previewUrl = o.value(QStringLiteral("preview_url")).toString();
            it.fileSizeBytes = o.value(QStringLiteral("file_size")).toVariant().toLongLong();
            it.subscriptions = o.value(QStringLiteral("subscriptions")).toInt(0);
            it.favorited = o.value(QStringLiteral("favorited")).toInt(0);
            it.starRating = o.value(QStringLiteral("star_rating")).toInt(0);
            it.totalVotes = o.value(QStringLiteral("total_votes")).toInt(0);

            const QString creatorId = o.value(QStringLiteral("creator")).toString();
            it.author = creatorNames.value(creatorId, creatorId);

            QString rawRating;
            for (const QJsonValue &tv : o.value(QStringLiteral("tags")).toArray()) {
                const QJsonObject to = tv.toObject();
                const QString t = to.value(QStringLiteral("tag")).toString();
                if (t.isEmpty()) continue;
                const QString low = t.toLower();
                if (low == QLatin1String("scene")) it.type = WallpaperType::Scene;
                else if (low == QLatin1String("video")) it.type = WallpaperType::Video;
                else if (low == QLatin1String("web")) it.type = WallpaperType::Web;
                else if (low == QLatin1String("application")) it.type = WallpaperType::Application;
                else if (low == QLatin1String("everyone") || low == QLatin1String("questionable") || low == QLatin1String("mature")) {
                    rawRating = t;
                } else if (low != QLatin1String("wallpaper")) {
                    it.tags.append(t);
                }
            }
            it.ageRating = inferAgeRating(rawRating, it.title, it.tags);
            items.append(std::move(it));
        }

        const int curPage = browseData.value(QStringLiteral("current_page")).toInt(1);
        const int totPages = browseData.value(QStringLiteral("total_pages")).toInt(1);
        const int totCount = browseData.value(QStringLiteral("total_count")).toInt(items.size());
        Q_EMIT pageLoaded(items, curPage, totPages, totCount);
    });
}

void WorkshopApiClient::fetchImage(const QString &url, const QString &cacheKey, bool thumbnail) {
    if (url.isEmpty() || m_imageCache.contains(cacheKey) || m_inFlightImages.contains(cacheKey)) {
        return;
    }

    // Enforce HTTPS + strict Steam CDN allowlist to prevent SSRF or local file:// fetches
    const QUrl parsed(url);
    const QString host = parsed.host().toLower();
    const bool allowedHost =
        host == QLatin1String("steamusercontent.com") || host.endsWith(QStringLiteral(".steamusercontent.com")) ||
        host == QLatin1String("steamstatic.com") || host.endsWith(QStringLiteral(".steamstatic.com")) ||
        host == QLatin1String("steamcommunity.com") || host.endsWith(QStringLiteral(".steamcommunity.com")) ||
        host == QLatin1String("steamuserimages-a.akamaihd.net") ||
        host == QLatin1String("steamcdn-a.akamaihd.net") ||
        host == QLatin1String("steamcommunity-a.akamaihd.net");
    if (!parsed.isValid() || parsed.scheme().toLower() != QLatin1String("https") || !allowedHost) {
        return;
    }

    m_inFlightImages.insert(cacheKey);

    QString targetUrl = url;
    if (thumbnail && host.endsWith(QStringLiteral("steamusercontent.com")) && !targetUrl.contains(QLatin1Char('?'))) {
        targetUrl += QStringLiteral("?imw=268&imh=268&ima=fit&impolicy=Letterbox&imcolor=%23000000&letterbox=true");
    }

    QNetworkRequest req{QUrl(targetUrl)};
    const QString ver = QCoreApplication::applicationVersion().isEmpty()
                            ? QStringLiteral("0.4.0")
                            : QCoreApplication::applicationVersion();
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wayloom/%1").arg(ver));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);

    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey]() {
        m_inFlightImages.remove(cacheKey);
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        const QByteArray data = reply->readAll();
        if (data.size() > 25 * 1024 * 1024) { // 25 MB image safety cap
            return;
        }
        QPixmap px;
        if (px.loadFromData(data)) {
            if (m_imageCache.size() >= 240) {
                m_imageCache.clear();
            }
            m_imageCache.insert(cacheKey, px);
            Q_EMIT imageLoaded(cacheKey, px);
        }
    });
}

} // namespace wayloom
