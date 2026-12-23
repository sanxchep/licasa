#pragma once

#include "imaging/still_source_stamp.h"

#include <QObject>
#include <QSize>
#include <QUrl>
#include <QVariantMap>

#include <optional>

namespace Licasa {

class ImageResourcePolicy;

class ImageProbe final : public QObject {
    Q_OBJECT

  public:
    explicit ImageProbe(ImageResourcePolicy& resourcePolicy, QObject* parent = nullptr);

    // One metadata snapshot keeps size, animation, budget and file bytes in
    // agreement, and avoids repeated filesystem checks at the QML boundary.
    Q_INVOKABLE QVariantMap inspect(const QUrl& url) const;

  private:
    mutable std::optional<StillSourceStamp> lastProbeSource_;
    mutable quint64 lastProbeBudget_ = 0;
    mutable QVariantMap lastProbe_;
    ImageResourcePolicy& resourcePolicy_;
};

} // namespace Licasa
