#pragma once

#include <functional>

namespace Licasa {

// Test synchronization is installed only while a dedicated provider test is
// running. The caller keeps the callback alive until all provider work drains.
void setAsyncDecodeTestHook(std::function<void(const char*)>* hook);

// Names a point the provider's workers have reached to the installed hook, if any.
void notifyAsyncDecodeTest(const char* phase);

} // namespace Licasa
