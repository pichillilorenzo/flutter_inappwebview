#include <gtest/gtest.h>
#include <wrl.h>

#include "pending_resource_creation_test_cases.h"
#include "types/new_window_requested_args.h"

namespace flutter_inappwebview_plugin::test
{
  TEST(PendingCreationOwnership, CancelBeforeResourceArrives) {
    pending_creation_test::cancelBeforeResourceArrives();
  }
  TEST(PendingCreationOwnership, ReentrantCancellationDuringRelease) {
    pending_creation_test::cancellationCommitsBeforeReentrantRelease();
  }
  TEST(PendingCreationOwnership, CancelAfterTransferDoesNotDestroyTransferredHost) {
    pending_creation_test::handoffSurvivesRequestCancellation();
  }
  TEST(PendingCreationOwnership, FailedViewConstructionReleasesHost) {
    pending_creation_test::failedViewConstructionReleasesHandoff();
  }
  TEST(PendingCreationOwnership, CommittedCreationUsesNormalDisposal) {
    pending_creation_test::committedCreationCannotBeCancelled();
  }
  TEST(PendingCreationOwnership, CancelledCaptureRejectsFallbackHost) {
    pending_creation_test::cancellationRejectsReplacementHost();
  }
  TEST(PendingCreationOwnership, PendingDestructionReleasesHost) {
    pending_creation_test::pendingOwnerDestructionReleasesHost();
  }
  TEST(PendingCreationOwnership, EarlyFinishExitCompletesPopup) {
    pending_creation_test::popupCleanupCompletesEarlyExitOnce();
  }
  TEST(PendingCreationOwnership, SuccessfulFinishKeepsPopupTarget) {
    pending_creation_test::popupCleanupPreservesSuccessfulTarget();
  }

  namespace
  {
    class PopupArgs final : public Microsoft::WRL::RuntimeClass<
      Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
      ICoreWebView2NewWindowRequestedEventArgs>
    {
    public:
      int handledCalls = 0;
      int newWindowCalls = 0;
      ICoreWebView2* target = nullptr;
      HRESULT STDMETHODCALLTYPE get_Uri(LPWSTR*) override { return E_NOTIMPL; }
      HRESULT STDMETHODCALLTYPE put_NewWindow(ICoreWebView2* window) override {
        ++newWindowCalls;
        target = window;
        return S_OK;
      }
      HRESULT STDMETHODCALLTYPE get_NewWindow(ICoreWebView2**) override { return E_NOTIMPL; }
      HRESULT STDMETHODCALLTYPE put_Handled(BOOL handled) override {
        EXPECT_TRUE(handled);
        ++handledCalls;
        return S_OK;
      }
      HRESULT STDMETHODCALLTYPE get_Handled(BOOL*) override { return E_NOTIMPL; }
      HRESULT STDMETHODCALLTYPE get_IsUserInitiated(BOOL*) override { return E_NOTIMPL; }
      HRESULT STDMETHODCALLTYPE GetDeferral(ICoreWebView2Deferral**) override { return E_NOTIMPL; }
      HRESULT STDMETHODCALLTYPE get_WindowFeatures(ICoreWebView2WindowFeatures**) override { return E_NOTIMPL; }
    };

    class PopupDeferral final : public Microsoft::WRL::RuntimeClass<
      Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ICoreWebView2Deferral>
    {
    public:
      int completeCalls = 0;
      std::function<void()> onComplete;
      HRESULT STDMETHODCALLTYPE Complete() override {
        ++completeCalls;
        if (onComplete) onComplete();
        return S_OK;
      }
    };

    std::shared_ptr<NewWindowRequestedArgs> popupRequest(PopupArgs* args, PopupDeferral* deferral)
    {
      wil::com_ptr<ICoreWebView2NewWindowRequestedEventArgs> argsRef;
      wil::com_ptr<ICoreWebView2Deferral> deferralRef;
      argsRef.copy_from(args);
      deferralRef.copy_from(deferral);
      return std::make_shared<NewWindowRequestedArgs>(std::move(argsRef), std::move(deferralRef));
    }
  }

  TEST(PendingCreationPopup, CancellationAndReentrantOwnerCleanupCompleteOnce)
  {
    auto args = Microsoft::WRL::Make<PopupArgs>();
    auto deferral = Microsoft::WRL::Make<PopupDeferral>();
    auto request = popupRequest(args.Get(), deferral.Get());
    deferral->onComplete = [&] { EXPECT_FALSE(request->complete()); };
    EXPECT_TRUE(request->complete());
    EXPECT_FALSE(request->complete());
    EXPECT_EQ(args->handledCalls, 1);
    EXPECT_EQ(args->newWindowCalls, 0);
    EXPECT_EQ(deferral->completeCalls, 1);
  }

  TEST(PendingCreationPopup, SuccessPreservesTargetAcrossLateCancellation)
  {
    auto args = Microsoft::WRL::Make<PopupArgs>();
    auto deferral = Microsoft::WRL::Make<PopupDeferral>();
    auto request = popupRequest(args.Get(), deferral.Get());
    // The recording double only compares this pointer; it never dereferences it.
    auto* target = reinterpret_cast<ICoreWebView2*>(args.Get());
    EXPECT_TRUE(request->complete(target));
    EXPECT_FALSE(request->complete());
    EXPECT_EQ(args->target, target);
    EXPECT_EQ(args->newWindowCalls, 1);
    EXPECT_EQ(args->handledCalls, 1);
    EXPECT_EQ(deferral->completeCalls, 1);
  }

  TEST(PendingCreationPopup, LocalCleanupCompletesAnAbandonedFinish)
  {
    auto args = Microsoft::WRL::Make<PopupArgs>();
    auto deferral = Microsoft::WRL::Make<PopupDeferral>();
    auto request = popupRequest(args.Get(), deferral.Get());
    {
      PendingResourceCreation<std::shared_ptr<NewWindowRequestedArgs>> cleanup(
        [](const auto& popup) { popup->complete(); });
      cleanup.attach(request);
    }
    EXPECT_EQ(args->handledCalls, 1);
    EXPECT_EQ(args->newWindowCalls, 0);
    EXPECT_EQ(deferral->completeCalls, 1);
    EXPECT_FALSE(request->complete());
  }
}
