#pragma once

// Helpers for the hostile-input harnesses. Each harness is one function that takes an untrusted
// input: fuzz_entry.cpp hands it to libFuzzer, replay_main.cpp runs saved inputs through it.

#include <QByteArray>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#define LICASA_FUZZ_CHECK(condition)                                                               \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            std::fprintf(stderr, "Fuzz invariant failed: %s at %s:%d\n", #condition, __FILE__,     \
                         __LINE__);                                                                \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)

namespace Licasa::Fuzz {

// One offscreen application with private settings and caches, the build's image plugins and
// only fatal messages.
void ensureApplication();

QByteArray bytesOf(const std::uint8_t* data, std::size_t size);

// Writes `bytes` to a per-process scratch file of that name and returns its path.
QString workFile(const QString& name, const QByteArray& bytes);
void removeWorkFile(const QString& name);

// Splits [big-endian first length of `prefix` bytes][first][second]; the length is clamped.
struct Split {
    QByteArray first;
    QByteArray second;
};
Split splitPrefixed(const QByteArray& input, int prefix);

} // namespace Licasa::Fuzz
