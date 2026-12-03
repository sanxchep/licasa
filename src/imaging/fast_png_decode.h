#pragma once

#include <QImage>
#include <QString>

#include <atomic>

namespace Licasa {
// Decode an ordinary 8-bit RGB or RGBA PNG with libdeflate. The result has the
// pixels and format Qt's reader produces. Every other PNG, and every damaged one,
// returns no image: the caller then keeps Qt's reader and its error reporting.
QImage readFastPng(const QString& path, quint64 maximumPixels, const std::atomic_bool* cancelled);
} // namespace Licasa
