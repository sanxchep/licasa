#include "imaging/async_decode_test_hook.h"

#include <atomic>

namespace Licasa {
namespace {
std::atomic<std::function<void(const char*)>*> asyncDecodeTestHook{nullptr};
} // namespace

void setAsyncDecodeTestHook(std::function<void(const char*)>* hook)
{
    asyncDecodeTestHook.store(hook, std::memory_order_release);
}

void notifyAsyncDecodeTest(const char* phase)
{
    if (auto* hook = asyncDecodeTestHook.load(std::memory_order_acquire)) {
        (*hook)(phase);
    }
}

} // namespace Licasa
