#pragma once

#include <string>

namespace Licasa::Isolation {
// Reduces the calling process to what decoding an already open file needs: it can open no file,
// reach no network, start no program and signal no other process. It can still ask whether a path
// exists (stat). Every thread is covered and it cannot be undone. False, with the reason, if the
// kernel refuses; the caller must then read nothing.
bool sandboxDecodeWorker(std::string* failure);
} // namespace Licasa::Isolation
