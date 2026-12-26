#pragma once

#include <string>

#include "la/types.h"

namespace la {

enum class State { Grounded, Armed, Approach, Touchdown };

inline const char* stateName(State s) {
  switch (s) {
    case State::Grounded: return "grounded";
    case State::Armed: return "armed";
    case State::Approach: return "approach";
    case State::Touchdown: return "touchdown";
  }
  return "grounded";
}

struct Events {
  bool approachStarted = false;
  bool approachEnded = false;
  bool firstContact = false;
  bool bounce = false;
  bool liveUpdate = false;
  bool finalized = false;
  bool discarded = false;
  bool touchAndGo = false;
  const char* discardReason = nullptr; // static string literal, never allocated
};

// Pure landing state machine. It knows nothing about MSFS: callers feed Frames
// and forward Events. All time comparisons use simulation time.
class Detector {
 public:
  explicit Detector(Config cfg = {});

  // Processes one valid simulation frame. Paused frames should simply not be
  // passed in.
  Events step(const Frame& frame);

  // Hard reset (flight reload, aircraft change): discards an in-progress landing
  // and forgets timing state. `reason` must be a string literal.
  Events reset(const char* reason = "reset");

  State state() const { return state_; }
  bool hasActiveLanding() const { return state_ == State::Touchdown; }
  const LandingResult& result() const { return result_; }
  const Config& config() const { return cfg_; }

  // Updates rating boundaries without resetting the state machine. An active
  // landing's rating is recomputed immediately.
  void setRatingThresholds(const RatingThresholds& thresholds);

  // Return true if lowering the display threshold ended an active approach.
  bool setApproachAglFt(double ft);

 private:
  struct RingItem {
    double t = 0.0;
    double vsFpm = 0.0;
    bool onGround = true;
  };

  void ringPush(double t, double vsFpm, bool onGround);
  double fallbackRateFpm(double contactT, double currentVsFpm) const;

  void beginFirstContact(Events& ev);
  void beginBounce(Events& ev);
  void startGWindow(int contactIndex, double contactT, double gPeak, double accelPeak);
  void closeGWindow(Events& ev, bool emitLive);
  void updateGWindow(const Frame& f);
  void updateDerived();
  void clearLanding();
  void discardActive(Events& ev, const char* reason, bool touchAndGo);
  void setApproachEnded(Events& ev);

  Config cfg_;
  State state_ = State::Grounded;

  bool havePrev_ = false;
  Frame prev_{};
  double lastT_ = -1.0;

  // Arming / approach.
  double airborneSince_ = -1.0;
  double maxAgl_ = 0.0;

  // Contact debounce (also used for bounces).
  bool pendingContact_ = false;
  Frame pendingFrame_{};
  double pendingContactT_ = 0.0;
  double pendingLatchBefore_ = 0.0;
  double pendingGPeak_ = 1.0;
  double pendingAccelPeak_ = 0.0;
  double pendingAirBefore_ = -1.0;

  // Touchdown-phase timing.
  double airSince_ = -1.0;       // start of the current off-ground interval
  double lastContactT_ = 0.0;    // actual time of the latest contact

  // G window.
  int gWindowContact_ = -1;
  double gWindowEnd_ = 0.0;

  LandingResult result_;

  static constexpr int kRingSize = 256;
  RingItem ring_[kRingSize]{};
  int ringHead_ = 0;
  int ringCount_ = 0;
};

}  // namespace la
