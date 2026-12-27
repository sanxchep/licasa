#pragma once

#include <QCoreApplication>

#include <array>

// The RAW reader's messages. A decoder worker names one by its English text and the application
// translates it, so Licasa never shows words that a worker made up.
namespace Licasa::RawErrors {
inline constexpr const char* outOfMemory =
    QT_TRANSLATE_NOOP("RawHandler", "There is not enough memory to read this RAW image.");
inline constexpr const char* damaged =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW image is damaged or reading was cancelled.");
inline constexpr const char* noInteractiveMemory = QT_TRANSLATE_NOOP(
    "RawHandler", "There is not enough memory to prepare the interactive RAW raster.");
inline constexpr const char* overLimit =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW image exceeds the selected image limit.");
inline constexpr const char* cancelled =
    QT_TRANSLATE_NOOP("RawHandler", "RAW reading was cancelled.");
inline constexpr const char* overAllowance = QT_TRANSLATE_NOOP(
    "RawHandler", "The RAW image exceeds the bounded metadata or input allowance.");
inline constexpr const char* unreadable =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW image could not be read: %1.");
inline constexpr const char* noDimensions =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW decoder cannot report valid image dimensions.");
inline constexpr const char* damagedMetadata =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW metadata is damaged or reading was cancelled.");
// About the worker itself.
inline constexpr const char* workerStopped =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW decoder stopped unexpectedly.");
inline constexpr const char* workerStalled =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW decoder stopped responding.");
inline constexpr const char* workerUnavailable =
    QT_TRANSLATE_NOOP("RawHandler", "The RAW decoder could not be started.");
// Never translated: a developer message, and the plugin loader's own.
inline constexpr const char* noPreview =
    "No usable embedded preview is available; full RAW development is required.";
inline constexpr const char* missingDecoder =
    "The image decoder is missing from this Licasa installation.";

inline constexpr std::array all{
    outOfMemory,   damaged,           noInteractiveMemory, overLimit,       cancelled,
    overAllowance, unreadable,        noDimensions,        damagedMetadata, workerStopped,
    workerStalled, workerUnavailable, noPreview,           missingDecoder};
} // namespace Licasa::RawErrors
