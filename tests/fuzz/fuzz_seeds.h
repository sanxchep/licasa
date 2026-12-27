#pragma once

#include <QString>

namespace Licasa::Fuzz {

// Small images in every format Qt can write, for tools/run_fuzzers.py to build seeds from.
bool writeSeedImages(const QString& directory);

} // namespace Licasa::Fuzz
