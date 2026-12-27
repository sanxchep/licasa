#pragma once

// The tests of AsyncImageProvider and the readers behind it. The test functions are defined
// by subject in tst_async_image_provider*.cpp and run in the order declared here.

#include <QObject>

class AsyncImageProviderTest final : public QObject {
    Q_OBJECT

  private slots:
    void initTestCase();

    void pairedPreviewPresentsWhileFullStillOwnsAdmission();
    void cancelledFullKeepsPreviewAndGateAliveDuringDrain();
    void keeperLaunchFailureCanCancelBeforeSerialAdmission_data();
    void keeperLaunchFailureCanCancelBeforeSerialAdmission();
    void pairedCancellationKeepsAdmission_data();
    void pairedCancellationKeepsAdmission();
    void rewriteKeepingSizeAndTimeIsReadAgain_data();
    void rewriteKeepingSizeAndTimeIsReadAgain();
    void cancelledDecodeCannotPublishAfterScopeCacheRetirement();
    void pairedFullCancelledWhileWaitingForAdmission();
    void keeperLaunchFailureFallsBack_data();
    void keeperLaunchFailureFallsBack();

#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
    void svgzInputKeepsExactBytesAndNativeRendering();
    void svgzInputRejectsBoundsCancellationAndNonExactGzip();
#endif

    void plainXpmMatchesNativePixelsAndRejectsMalformedOrOverBudgetInput();
    void decodingSurvivesTheFileBeingRewrittenInPlace();
    void completionIsDeliveredOnResponseThread_data();
    void completionIsDeliveredOnResponseThread();
    void gzipInputThatInflatesTooFarIsNotDecoded();
    void parallelPairsJoinEitherRequestOrder_data();
    void parallelPairsJoinEitherRequestOrder();
    void presentedPreviewRemainsAvailableToLateFullRequest();
    void failedPreviewReleasesLateFullWithoutForgettingRole();
    void duplicateOrMismatchedRequestCannotReplaceLivePair();
    void clearingPairsKeepsThoseOfPicturesStillShown();
    void pairRegistryIsBoundedWithoutEvictingUnmatchedCounterpart();
    void concurrentRoleClaimsShareOnePair();
    void providerPairingIsIndependentOfRequestOrder_data();
    void providerPairingIsIndependentOfRequestOrder();

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
    void webpBaseEligibilityRejectsExtendedAndOversizedInput();
    void simpleWebpPreviewUsesBoundedBufferAndRejectsCancellation();
    void fullWebpMatchesQtAndCanStop();
#endif

#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
    void largeGrayTiffPreviewStaysBoundedAndCancelable();
    void deflateRgbTiffPreviewKeepsPixelsAndBudget();
#endif

    void nearbyPreviewPreparesWhileFullDecoderOwnsGate();
    void largeWebpNearbyPreviewRespectsDistanceAndMemory();
    void ordinaryPnmPreviewPreservesFullDetail_data();
    void ordinaryPnmPreviewPreservesFullDetail();
    void pairedPreviewDoesNotMakeFullDetailWait();
    void moreStillFormatsAreReadyOnNext_data();
    void moreStillFormatsAreReadyOnNext();
    void pnmPreviewBeforeFullDetailReadsTheFileOnce();
    void largePngPreviewReusesItsDecodedFullBase();

#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    void truncatedFastPngReleasesPartialRasters();
    void largePngGetsBoundedNearbyPreview();
    void fastPngRgbPreviewRespectsPixelsAndCancellation();
#endif

    void selectedPreviewDoesNotWaitForCancelledFullDecodeGate();
    void navigationCancelsQueuedImageBeforeDecodingTheNextOne();
    void nearbyPreviewsKeepTinySourcesAtNativeSize_data();
    void nearbyPreviewsKeepTinySourcesAtNativeSize();
    void nearbyPreviewsFollowViewportSizeChanges();
    void nearbyPreviewsStayWithinTheSelectedMemoryBudget();
    void destructionDrainsQueuedWorkOnTheWorker();
};
