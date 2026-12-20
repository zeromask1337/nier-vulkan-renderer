#pragma once
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <atomic>
#include <cstdint>

namespace dxvk::nier {

  // One CPU-side decision per write. A timeout always executes the original
  // command. No resource is rebound and the source is never reconstructed.
  class DepthTicket {
    enum class State { Pending, Needed, Overwritten };
    std::mutex lock;
    std::condition_variable changed;
    State state = State::Pending;

  public:
    enum class Action { Copy, Skip, Timeout };

    void finish(bool overwritten) {
      {
        std::lock_guard guard(lock);
        if (state != State::Pending)
          return;
        state = overwritten ? State::Overwritten : State::Needed;
      }
      changed.notify_one();
    }

    Action take(uint32_t budgetUs) {
      std::unique_lock guard(lock);
      if (state == State::Pending && (!budgetUs ||
          !changed.wait_for(guard, std::chrono::microseconds(budgetUs),
              [&] { return state != State::Pending; }))) {
        state = State::Needed;
        return Action::Timeout;
      }
      return state == State::Overwritten ? Action::Skip : Action::Copy;
    }
  };

  struct DepthStats {
    std::atomic_uint skipped{0}, timedOut{0}, needed{0};
  };

}
