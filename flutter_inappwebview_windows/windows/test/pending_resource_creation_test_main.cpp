#include <exception>
#include <iostream>
#include <utility>

#include "pending_resource_creation_test_cases.h"

int main()
{
  using namespace flutter_inappwebview_plugin::test::pending_creation_test;
  const std::pair<const char*, void (*)()> cases[] = {
    {"cancelBeforeResourceArrives", cancelBeforeResourceArrives},
    {"cancellationCommitsBeforeReentrantRelease", cancellationCommitsBeforeReentrantRelease},
    {"handoffSurvivesRequestCancellation", handoffSurvivesRequestCancellation},
    {"failedViewConstructionReleasesHandoff", failedViewConstructionReleasesHandoff},
    {"committedCreationCannotBeCancelled", committedCreationCannotBeCancelled},
    {"cancellationRejectsReplacementHost", cancellationRejectsReplacementHost},
    {"pendingOwnerDestructionReleasesHost", pendingOwnerDestructionReleasesHost},
    {"popupCleanupCompletesEarlyExitOnce", popupCleanupCompletesEarlyExitOnce},
    {"popupCleanupPreservesSuccessfulTarget", popupCleanupPreservesSuccessfulTarget},
  };
  for (const auto& [name, run] : cases) {
    try {
      run();
    }
    catch (const std::exception& error) {
      std::cerr << "FAIL " << name << ": " << error.what() << '\n';
      return 1;
    }
    std::cout << "PASS " << name << '\n';
  }
  return 0;
}
