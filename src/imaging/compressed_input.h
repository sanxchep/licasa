#pragma once

class QString;

namespace Licasa {
// Qt's SVG reader inflates a gzip file into memory however far that goes, and takes such
// a file by its content, whatever it is called: a megabyte can ask for gigabytes. False
// for a file that inflates past what a picture may; anything that is not gzip is within it.
// Call this before asking a QImageReader for the size or the pixels of a user's file.
bool inflatesWithinLimit(const QString& path);
} // namespace Licasa
