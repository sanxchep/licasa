#pragma once

#include <QByteArray>
#include <QIODevice>
#include <QImageIOHandler>

namespace Licasa {
// Reads a RAW file in a sandboxed decoder worker, so that LibRaw never runs in the application.
// It takes the same settings from its input, and leaves the same state there, as that reader.
QImageIOHandler* createIsolatedRawHandler(QIODevice* device, const QByteArray& format);
} // namespace Licasa
