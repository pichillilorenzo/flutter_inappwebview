#pragma once

#include <functional>
#include <memory>
#include <stdexcept>
#include <vector>

#include "../types/one_shot_callback.h"
#include "../types/pending_resource_creation.h"

namespace flutter_inappwebview_plugin::test::pending_creation_test
{
  inline void require(bool condition, const char* message)
  {
    if (!condition) throw std::runtime_error(message);
  }

  inline void cancelBeforeResourceArrives()
  {
    std::vector<int> released;
    {
      PendingResourceCreation<int> request([&](int resource) { released.push_back(resource); });
      require(request.cancel(), "pending request did not cancel");
      require(!request.attach(11), "cancelled request accepted a late host");
      require(!request.complete() && !request.cancel(), "cancelled request completed twice");
    }
    require(released == std::vector<int>{11}, "late host was not released exactly once");
  }

  inline void cancellationCommitsBeforeReentrantRelease()
  {
    int releases = 0;
    PendingResourceCreation<int>* observed = nullptr;
    PendingResourceCreation<int> request([&](int resource) {
      require(resource == 12, "wrong host released");
      ++releases;
      require(!observed->cancel() && !observed->complete(), "reentrant release completed the request again");
    });
    observed = &request;
    require(request.attach(12), "host was not attached");
    require(request.cancel(), "owned host did not cancel");
    require(releases == 1, "host was not released during cancellation");
  }

  inline void handoffSurvivesRequestCancellation()
  {
    std::vector<int> released;
    PendingResourceCreation<int> request([&](int host) { released.push_back(host); });
    require(request.attach(13), "host was not attached");
    {
      PendingResourceCreation<int> handoff([&](int host) { released.push_back(host); });
      require(handoff.attach(request.take(13)), "host did not transfer");
      require(request.cancel(), "request was no longer cancellable during handoff");
      require(released.empty(), "request destroyed a transferred host");
    }
    require(released == std::vector<int>{13}, "handoff did not release its host exactly once");
  }

  inline void failedViewConstructionReleasesHandoff()
  {
    struct ConstructionFailure {};
    std::vector<int> released;
    PendingResourceCreation<int> request([&](int host) { released.push_back(host); });
    require(request.attach(14), "host was not attached");
    try {
      PendingResourceCreation<int> handoff([&](int host) { released.push_back(host); });
      require(handoff.attach(request.take(14)), "host did not transfer");
      throw ConstructionFailure{};
    }
    catch (const ConstructionFailure&) {}
    require(request.complete(), "failed creation did not complete");
    require(released == std::vector<int>{14}, "failed handoff leaked or destroyed its host twice");
  }

  inline void committedCreationCannotBeCancelled()
  {
    std::vector<int> released;
    PendingResourceCreation<int> request([&](int host) { released.push_back(host); });
    require(request.attach(15), "host was not attached");
    {
      PendingResourceCreation<int> view([&](int host) { released.push_back(host); });
      require(view.attach(request.take(15)), "view did not acquire its host");
      require(request.complete(), "success did not commit");
      require(!request.cancel(), "committed creation accepted pending cancellation");
      require(released.empty(), "committing disposed the live view");
    }
    require(released == std::vector<int>{15}, "normal view disposal did not own the host");
  }

  inline void cancellationRejectsReplacementHost()
  {
    std::vector<int> released;
    PendingResourceCreation<int> request([&](int host) { released.push_back(host); });
    require(request.attach(16), "first host was not attached");
    {
      PendingResourceCreation<int> view([&](int host) { released.push_back(host); });
      require(view.attach(request.take(16)), "first view did not acquire its host");
      require(request.cancel(), "cancellation during capture did not win");
    }
    require(!request.attach(17), "cancelled request accepted a fallback host");
    require(released == std::vector<int>({16, 17}), "fallback or first host leaked or was released twice");
  }

  inline void pendingOwnerDestructionReleasesHost()
  {
    int releases = 0;
    {
      PendingResourceCreation<int> request([&](int host) {
        require(host == 18, "destructor released another host");
        ++releases;
      });
      require(request.attach(18), "host was not attached");
    }
    require(releases == 1, "pending destruction did not release its host once");
  }

  inline void popupCleanupCompletesEarlyExitOnce()
  {
    using Completion = OneShotCallback<std::function<void(int)>>;
    int count = 0;
    int target = -1;
    const auto popup = std::make_shared<Completion>([&](int window) { ++count; target = window; });
    {
      PendingResourceCreation<std::shared_ptr<Completion>> cleanup(
        [](const auto& request) { request->invoke(0); });
      cleanup.attach(popup);
    }
    require(count == 1 && target == 0, "early finish exit left its popup deferred");
    require(!popup->invoke(19), "late popup success replaced cancellation");
  }

  inline void popupCleanupPreservesSuccessfulTarget()
  {
    using Completion = OneShotCallback<std::function<void(int)>>;
    int count = 0;
    int target = -1;
    const auto popup = std::make_shared<Completion>([&](int window) { ++count; target = window; });
    {
      PendingResourceCreation<std::shared_ptr<Completion>> cleanup(
        [](const auto& request) { request->invoke(0); });
      cleanup.attach(popup);
      require(popup->invoke(20), "popup target was not committed");
    }
    require(count == 1 && target == 20, "cleanup overwrote the successful popup target");
  }
}
