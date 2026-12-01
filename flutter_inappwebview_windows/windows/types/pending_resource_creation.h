#pragma once

#include <functional>
#include <utility>

namespace flutter_inappwebview_plugin
{
  // Platform-thread ownership survives callbacks without retaining a manager.
  // Cancellation releases only a resource still owned by this request.
  template<typename Resource>
  class PendingResourceCreation
  {
  public:
    explicit PendingResourceCreation(std::function<void(Resource)> release)
      : release_(std::move(release))
    {}

    ~PendingResourceCreation()
    {
      releaseResource();
    }

    PendingResourceCreation(const PendingResourceCreation&) = delete;
    PendingResourceCreation& operator=(const PendingResourceCreation&) = delete;

    bool pending() const { return phase_ == Phase::pending; }

    bool attach(Resource resource)
    {
      if (resource == Resource{}) {
        return false;
      }
      if (resource == resource_) {
        return pending();
      }
      if (!pending() || resource_ != Resource{}) {
        release_(resource);
        return false;
      }
      resource_ = resource;
      return true;
    }

    Resource take(Resource expected)
    {
      if (!pending() || resource_ != expected) {
        return Resource{};
      }
      return std::exchange(resource_, Resource{});
    }

    bool complete()
    {
      if (!pending()) {
        return false;
      }
      phase_ = Phase::completed;
      releaseResource();
      return true;
    }

    bool cancel()
    {
      if (!pending()) {
        return false;
      }
      phase_ = Phase::cancelled;
      releaseResource();
      return true;
    }

  private:
    enum class Phase { pending, completed, cancelled };
    Phase phase_ = Phase::pending;
    Resource resource_{};
    std::function<void(Resource)> release_;

    void releaseResource()
    {
      const auto resource = std::exchange(resource_, Resource{});
      if (resource != Resource{}) {
        release_(resource);
      }
    }
  };
}
