#pragma once

#include <QSaveFile>

#include <atomic>

namespace Licasa {

// QSaveFile that replaces the destination only when every byte reached the file.
// Qt 6.4's commit() can report success and install a truncated file when the last
// buffered write fails (a full disk), and some image writers ignore short writes.
class CheckedSaveFile final : public QSaveFile {
  public:
    using QSaveFile::QSaveFile;

    // Writes are unbuffered, so each one reaches the file while it can be checked.
    bool open(OpenMode mode) override;

    // Replaces the destination. After any failed or short write, discards the new
    // file instead, leaves the destination as it was and sets errorString().
    bool commitChecked();

    // Once the flag is set, writes fail, so an encoder stops early and nothing is
    // replaced. The flag must outlive this file.
    void setCancellation(const std::atomic_bool* cancelled) { cancelled_ = cancelled; }

    // True after a write failed or fell short.
    bool failed() const { return writeFailed_ || error() != QFileDevice::NoError; }

    // Why the destination could not be written, in words a person can act on.
    // It never contains a path: callers log it.
    QString failureReason() const;

  protected:
    qint64 writeData(const char* data, qint64 size) override;

  private:
    const std::atomic_bool* cancelled_ = nullptr;
    bool writeFailed_ = false;
};

} // namespace Licasa
