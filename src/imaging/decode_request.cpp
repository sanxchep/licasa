#include "imaging/decode_request.h"

#include <QCryptographicHash>
#include <QUrl>
#include <QUrlQuery>

namespace Licasa {
namespace {

bool queryBooleanValue(const QUrlQuery& query, const QString& key, bool defaultValue)
{
    if (!query.hasQueryItem(key)) {
        return defaultValue;
    }

    const QString value = query.queryItemValue(key).trimmed().toLower();
    return value == QStringLiteral("1") || value == QStringLiteral("true") ||
           value == QStringLiteral("yes") || value == QStringLiteral("on");
}

} // namespace

DecodeRequest parseDecodeRequest(const QString& id, const QSize& requestedSize)
{
    QString payload = id;
    if (payload.startsWith('/')) {
        payload.remove(0, 1);
    }

    QString queryString;
    const int queryPosition = payload.indexOf('?');
    if (queryPosition >= 0) {
        queryString = payload.mid(queryPosition + 1);
        payload = payload.left(queryPosition);
    }

    DecodeRequest request;
    request.requestedSize = requestedSize;
    const int slashPosition = payload.indexOf('/');
    const QString encodedPath = slashPosition >= 0 ? payload.mid(slashPosition + 1) : payload;
    request.filePath = QUrl::fromPercentEncoding(encodedPath.toUtf8());

    const QUrlQuery query(queryString);
    request.editParameters = editParametersFromQuery(query);
    request.colorManagedRendering = queryBooleanValue(query, QStringLiteral("cm"), true);
    const QString decodeStage = query.queryItemValue(QStringLiteral("licasa_stage"));
    request.fullDetail = decodeStage == QStringLiteral("full") ||
                         decodeStage == QStringLiteral("raw-fast") ||
                         decodeStage == QStringLiteral("raw-interactive");
    request.rawFastDevelopment = decodeStage == QStringLiteral("raw-fast");
    request.rawInteractiveDevelopment = decodeStage == QStringLiteral("raw-interactive");
    request.fullBaseHandoff =
        !request.fullDetail && queryBooleanValue(query, QStringLiteral("licasa_handoff"), false);
    request.fullFollows = !request.fullDetail &&
                          queryBooleanValue(query, QStringLiteral("licasa_full_follows"), false);
    const QString parallelStage = query.queryItemValue(QStringLiteral("licasa_parallel"));
    request.parallelPreview = parallelStage == QStringLiteral("preview") && !request.fullDetail;
    request.speculativeFull = parallelStage == QStringLiteral("full") && request.fullDetail;
    const QString pairId = query.queryItemValue(QStringLiteral("licasa_pair"));
    if (!pairId.isEmpty() && (request.parallelPreview || request.speculativeFull)) {
        QUrlQuery commonQuery(query);
        for (const auto* key :
             {"licasa_stage", "licasa_width", "licasa_height", "licasa_parallel", "licasa_pair"}) {
            commonQuery.removeAllQueryItems(QString::fromLatin1(key));
        }
        request.pairId = pairId;
        request.pairFingerprint = QCryptographicHash::hash(
            payload.toUtf8() + '\n' + commonQuery.query(QUrl::FullyEncoded).toUtf8(),
            QCryptographicHash::Sha256);
    }
    bool warmupOk = false;
    const int editWarmupRevision = query.queryItemValue(QStringLiteral("ew")).toInt(&warmupOk);
    request.editWarmupRequested = warmupOk && editWarmupRevision > 0;
    return request;
}

} // namespace Licasa
