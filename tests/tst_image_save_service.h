#pragma once

// The tests of ImageSaveService and the save and export operations behind it. The test
// functions are defined by subject in tst_image_save_service*.cpp and run in the order
// declared here.

#include "app/application_settings.h"
#include "imaging/image_resource_policy.h"
#include "media/motion/motion_photo_frame.h"

#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QObject>
#include <QTemporaryDir>

#include <memory>

class ImageSaveServiceTest final : public QObject {
    Q_OBJECT

    static QByteArray contentsOf(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

    static Licasa::MotionPhotoFrameRaster frameFromImage(const QImage& image)
    {
        Licasa::MotionPhotoFrameRaster frame;
        frame.size = image.size();
        frame.bytesPerLine = image.bytesPerLine();
        frame.rgba8888 =
            QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
        frame.iccProfile = image.colorSpace().iccProfile();
        return frame;
    }

  private slots:
    void initTestCase();

    void exportsEveryWriterFamilyAndAlias_data();
    void exportsEveryWriterFamilyAndAlias();
    void minimumScaleExportsEveryFormat_data();
    void minimumScaleExportsEveryFormat();
    void explicitDimensionsRespectEditorScaleLimits_data();
    void explicitDimensionsRespectEditorScaleLimits();
    void wbmpDimensionBoundariesAndIconCanvases();
    void formatSettingsChangeRealOutput();
    void invalidExportAndSourceAliasesPreserveFiles();
    void queuedSaveRejectsChangedSourceAndCopyExtension();
    void cancelledSaveKeepsTheDestination();
    void cancellationBeforeCommitKeepsTheDestination();
    void failedSaveIsLoggedOnce();
    void estimatesIdentifyOwnersAndCoalesceIndependently();
    void editedCopyPreservesResolutionFormatAndDensity_data();
    void editedCopyPreservesResolutionFormatAndDensity();
    void saveResultsIdentifyTheirRequestOwner_data();
    void saveResultsIdentifyTheirRequestOwner();
    void rejectedSaveDoesNotChangeTheActiveRequestOwner_data();
    void rejectedSaveDoesNotChangeTheActiveRequestOwner();
    void saveContinuesAfterRequestOwnerDestroyed_data();
    void saveContinuesAfterRequestOwnerDestroyed();
    void sharpenMatchesOriginalPixelStencil();
    void sharpenReusesOwnedRasterAndDetachesSharedRaster();
    void configurableImageLimitPersistsAndUpdatesDecoderBudget();
    void policyUpdatesStayResponsiveDuringActiveWork();
    void decodeSaveAndCancellationShareTheProcessingGate();
    void cropSizeEstimateMatchesSavedBytes();
    void cropSizeEstimateKeepsLatestQueuedCrop();
    void cropSizeEstimateUsesSuggestedFormatForOtherSources();
    void detectsAnimatedAndStaticImages();
    void previewAndSaveParametersUseTheSamePipeline();
    void normalizesUntrustedEditAndExportValues();
    void handlesNonFiniteDirectEditParameters();
    void honorsPreCancelledEditsWithoutMutation();
    void randomizedEditInputsRemainBounded();
    void malformedCorpusTerminatesSafely();
    void svgViewportMetadataMatchesInstalledReader_data();
    void svgViewportMetadataMatchesInstalledReader();
    void rejectsOversizedImageBeforeRasterAllocation();
    void keepsRepositoryEightKFixtureSupported();
    void oversizedPreviewRequiresNativeScaledDecode();
    void previewsImageAboveFullResolutionLimitAtBoundedSize();
    void shortWriteNeverReplacesTheOriginal_data();
    void shortWriteNeverReplacesTheOriginal();
    void overwritesOriginalAtomicallyWithRotation();
    void appendsAWritableExtensionForSaveAs();
    void cropsScalesAndForcesRequestedFormat();
    void savesOwnedMotionFrameAsIndependentCopy();
    void frameRejectsUnconfirmedResolvedDestination();
    void frameRejectsSourceAndAliases();
    void editedCopyRejectsSuffixlessWithoutTouchingExistingFile();
    void exportDestinationAndRasterContract_data();
    void exportDestinationAndRasterContract();

  private:
    QTemporaryDir settingsDirectory_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> resourcePolicy_;
};
