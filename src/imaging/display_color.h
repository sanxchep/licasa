#pragma once

#include <QColorSpace>
#include <QImage>

namespace Licasa {
// Pixels without a colour space are shown as sRGB.
inline bool hasDisplayColors(const QImage& image)
{
    return !image.colorSpace().isValid() || image.colorSpace() == QColorSpace(QColorSpace::SRgb);
}

// Converts where the pixels are: a second raster would double the memory of a
// large photo and cost more time than the conversion. QImage makes a copy of its
// own when something else still holds these pixels.
inline void convertToDisplayColorSpace(QImage& image)
{
    const QColorSpace display(QColorSpace::SRgb);
    if (!image.colorSpace().isValid()) {
        image.setColorSpace(display);
        return;
    }
    if (hasDisplayColors(image)) {
        return;
    }
    image.convertToColorSpace(display);
    if (image.colorSpace() == display) {
        return;
    }
    // Qt cannot convert every colour model in place.
    QImage converted = image.convertedToColorSpace(display);
    if (!converted.isNull()) {
        image = std::move(converted);
    }
}
} // namespace Licasa
