#include "fuzz_targets.h"

#ifdef LICASA_FUZZ_REPAIR_PNG
#include <zlib.h>

#include <algorithm>

extern "C" std::size_t LLVMFuzzerMutate(std::uint8_t* data, std::size_t size, std::size_t maximum);

namespace {
// PNG chunks carry CRC-32s, so without repair nearly every mutation stops at the first checksum.
void repairPngChecksums(std::uint8_t* data, std::size_t size)
{
    static const std::uint8_t signature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    std::uint8_t* const end = data + size;
    std::uint8_t* chunk = std::search(data, end, signature, signature + sizeof(signature));
    if (chunk == end) {
        return;
    }
    chunk += sizeof(signature);
    while (end - chunk >= 12) {
        const std::size_t length = (std::size_t(chunk[0]) << 24) | (std::size_t(chunk[1]) << 16) |
                                   (std::size_t(chunk[2]) << 8) | std::size_t(chunk[3]);
        if (length > std::size_t(end - chunk) - 12) {
            return;
        }
        const uLong checksum = crc32(0, chunk + 4, uInt(length + 4));
        std::uint8_t* const stored = chunk + 8 + length;
        for (int index = 0; index < 4; ++index) {
            stored[index] = std::uint8_t(checksum >> (24 - 8 * index));
        }
        chunk = stored + 4;
    }
}
} // namespace

extern "C" std::size_t LLVMFuzzerCustomMutator(std::uint8_t* data, std::size_t size,
                                               std::size_t maximum, unsigned int seed)
{
    const std::size_t mutated = LLVMFuzzerMutate(data, size, maximum);
    // A quarter of the inputs keep damaged checksums, so those checks stay exercised.
    if (seed % 4 != 0) {
        repairPngChecksums(data, mutated);
    }
    return mutated;
}
#endif

// libFuzzer's entry point for the harness named by LICASA_FUZZ_ENTRY.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    return Licasa::Fuzz::LICASA_FUZZ_ENTRY(data, size);
}
