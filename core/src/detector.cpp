#include "la/detector.h"

#include <cmath>

#include "la/rating.h"
#include "la/runway.h"

namespace la {

namespace {
constexpr double kEps = 1e-9;
}  // namespace

Detector::Detector(Config cfg) : cfg_(cfg) {}

bool Detector::setApproachAglFt(double ft) {
  if (!std::isfinite(ft) || ft <= 0.0 || ft == cfg_.approachAglFt) return false;
  const bool end = state_ == State::Approach && ft < cfg_.approachAglFt &&
                   havePrev_ && prev_.aglFt > ft;
  cfg_.approachAglFt = ft;
  if (end) state_ = State::Armed;
  return end;
}

void Detector::setRatingThresholds(const RatingThresholds& thresholds) {
  cfg_.rating = thresholds;
  updateDerived();
}

void Detector::ringPush(double t, double vsFpm, bool onGround) {
  ring_[ringHead_] = RingItem{t, vsFpm, onGround};
  ringHead_ = (ringHead_ + 1) % kRingSize;
  if (ringCount_ < kRingSize) ++ringCount_;
}

double Detector::fallbackRateFpm(double contactT, double currentVsFpm) const {
  const double t0 = contactT - cfg_.rateFallbackWindowSec;
  bool found = false;
  double best = 0.0;
  for (int i = 0; i < ringCount_; ++i) {
    const RingItem& r = ring_[i];
    if (r.onGround) continue;
    if (r.t < t0 - kEps || r.t >= contactT - kEps) continue;
    if (!found || r.vsFpm > best) {
      best = r.vsFpm;
      found = true;
    }
  }
  if (!found) return currentVsFpm > 0.0 ? currentVsFpm : 0.0;
  return best > 0.0 ? best : 0.0;
}

void Detector::startGWindow(int contactIndex, double contactT, double gPeak, double accelPeak) {
  gWindowContact_ = contactIndex;
  gWindowEnd_ = contactT + cfg_.gWindowSec;
  if (contactIndex >= 0 && contactIndex < result_.contactCount) {
    Contact& c = result_.contacts[contactIndex];
    if (gPeak > c.peakG) c.peakG = gPeak;
    if (accelPeak > c.accelBodyYPeak) c.accelBodyYPeak = accelPeak;
  }
}

void Detector::closeGWindow(Events& ev, bool emitLive) {
  if (gWindowContact_ < 0) return;
  gWindowContact_ = -1;
  updateDerived();
  if (emitLive && state_ == State::Touchdown) ev.liveUpdate = true;
}

void Detector::updateGWindow(const Frame& f) {
  if (gWindowContact_ < 0 || gWindowContact_ >= result_.contactCount) return;
  Contact& c = result_.contacts[gWindowContact_];
  if (f.gForce > c.peakG) c.peakG = f.gForce;
  if (f.accelBodyY > c.accelBodyYPeak) c.accelBodyYPeak = f.accelBodyY;
}

void Detector::updateDerived() {
  if (result_.contactCount <= 0) {
    result_.worstContactIndex = 0;
    result_.worstRateFpm = 0.0;
    result_.worstPeakG = 0.0;
    result_.rating = Rating::Stable;
    return;
  }

  int worst = 0;
  for (int i = 1; i < result_.contactCount; ++i) {
    const Contact& c = result_.contacts[i];
    const Contact& w = result_.contacts[worst];
    if (c.rateFpm > w.rateFpm + kEps) {
      worst = i;
    } else if (std::fabs(c.rateFpm - w.rateFpm) <= kEps && c.peakG > w.peakG + kEps) {
      worst = i;
    }
  }
  result_.worstContactIndex = worst;
  result_.worstRateFpm = result_.contacts[worst].rateFpm;
  result_.worstPeakG = result_.contacts[worst].peakG;
  // The rating is always based on the first touchdown; bounces are surfaced separately.
  result_.rating = overallRating(result_.contacts[0].rateFpm, result_.contacts[0].peakG, cfg_.rating);
}

void Detector::beginFirstContact(Events& ev) {
  const Frame f = pendingFrame_;
  const double contactT = pendingContactT_;

  Contact c;
  c.tSec = contactT;
  c.relativeTimeSec = 0.0;
  c.airBeforeSec = -1.0;

  const bool latchPlausible =
      f.touchdownFpm >= 0.0 && f.touchdownFpm <= cfg_.rateMaxFpm &&
      std::fabs(f.touchdownFpm - pendingLatchBefore_) > 0.1;
  if (latchPlausible) {
    c.rateFpm = f.touchdownFpm;
    c.rateSource = RateSource::Latch;
  } else {
    c.rateFpm = fallbackRateFpm(contactT, f.vsFpm);
    c.rateSource = RateSource::VsFallback;
  }

  c.peakG = pendingGPeak_;
  c.accelBodyYPeak = pendingAccelPeak_;
  c.iasKt = f.iasKt;
  c.gsKt = f.gsKt;
  c.pitchDeg = f.pitchDeg;
  c.bankDeg = f.bankDeg;
  c.crabDeg = wrap180(f.headingTrueDeg - f.trackTrueDeg);
  c.sideslipDeg = f.sideslipDeg;
  c.windFromTrueDeg = f.windFromTrueDeg;
  c.windSpeedKt = f.windSpeedKt;
  c.latDeg = f.latDeg;
  c.lonDeg = f.lonDeg;
  c.headingTrueDeg = f.headingTrueDeg;
  c.trackTrueDeg = f.trackTrueDeg;

  result_ = LandingResult{};
  result_.contacts[0] = c;
  result_.contactCount = 1;
  result_.firstContactTimeSec = contactT;
  result_.lastContactTimeSec = contactT;
  result_.simRate = f.simRate;

  state_ = State::Touchdown;
  lastContactT_ = contactT;
  airSince_ = -1.0;
  pendingContact_ = false;
  pendingAirBefore_ = -1.0;

  startGWindow(0, contactT, pendingGPeak_, pendingAccelPeak_);
  updateDerived();
  ev.firstContact = true;
}

void Detector::beginBounce(Events& ev) {
  const Frame f = pendingFrame_;
  const double contactT = pendingContactT_;

  // Close the previous contact's G window before opening a new one.
  closeGWindow(ev, false);

  const bool latchPlausible =
      f.touchdownFpm >= 0.0 && f.touchdownFpm <= cfg_.rateMaxFpm &&
      std::fabs(f.touchdownFpm - pendingLatchBefore_) > 0.1;

  const int idx = result_.contactCount;
  if (idx < kMaxContacts) {
    Contact c;
    c.tSec = contactT;
    c.relativeTimeSec = contactT - result_.firstContactTimeSec;
    c.airBeforeSec = pendingAirBefore_;
    if (latchPlausible) {
      c.rateFpm = f.touchdownFpm;
      c.rateSource = RateSource::Latch;
    } else {
      c.rateFpm = fallbackRateFpm(contactT, f.vsFpm);
      c.rateSource = RateSource::VsFallback;
    }
    c.peakG = pendingGPeak_;
    c.accelBodyYPeak = pendingAccelPeak_;
    c.iasKt = f.iasKt;
    c.gsKt = f.gsKt;
    c.pitchDeg = f.pitchDeg;
    c.bankDeg = f.bankDeg;
    c.crabDeg = wrap180(f.headingTrueDeg - f.trackTrueDeg);
    c.sideslipDeg = f.sideslipDeg;
    c.windFromTrueDeg = f.windFromTrueDeg;
    c.windSpeedKt = f.windSpeedKt;
    c.latDeg = f.latDeg;
    c.lonDeg = f.lonDeg;
    c.headingTrueDeg = f.headingTrueDeg;
    c.trackTrueDeg = f.trackTrueDeg;

    result_.contacts[idx] = c;
    result_.contactCount = idx + 1;
    startGWindow(idx, contactT, pendingGPeak_, pendingAccelPeak_);
  }

  result_.lastContactTimeSec = contactT;
  lastContactT_ = contactT;
  pendingContact_ = false;
  pendingAirBefore_ = -1.0;
  airSince_ = -1.0;

  updateDerived();
  ev.bounce = true;
  ev.liveUpdate = true;
}

Events Detector::step(const Frame& f) {
  Events ev;

  // Reject invalid frames. Any in-progress landing is discarded; the approach
  // state is cancelled. Nothing is queued or allocated while slew / high sim
  // rate / non-airplane frames keep arriving.
  const bool validRate = f.simRate > 0.0 && f.simRate <= cfg_.simRateMax + kEps;
  if (!f.airplane || f.slew || !validRate) {
    const char* reason = !f.airplane ? "not_airplane" : (f.slew ? "slew" : "sim_rate");
    if (state_ == State::Approach) ev.approachEnded = true;
    if (state_ == State::Touchdown) {
      ev.discarded = true;
      ev.discardReason = reason;
      result_ = LandingResult{};
    }
    state_ = State::Grounded;
    airborneSince_ = -1.0;
    maxAgl_ = 0.0;
    pendingContact_ = false;
    pendingAirBefore_ = -1.0;
    airSince_ = -1.0;
    lastContactT_ = 0.0;
    gWindowContact_ = -1;
    ringHead_ = 0;
    ringCount_ = 0;
    prev_ = f;
    lastT_ = f.timeSec;
    havePrev_ = true;
    return ev;
  }

  // Simulation time moving backwards means a discontinuity. Forget timing and
  // process this frame as a fresh start.
  if (havePrev_ && f.timeSec + 0.5 < lastT_) {
    if (state_ == State::Touchdown) {
      ev.discarded = true;
      ev.discardReason = "time_jump";
      result_ = LandingResult{};
    }
    if (state_ == State::Approach) ev.approachEnded = true;
    state_ = State::Grounded;
    airborneSince_ = -1.0;
    maxAgl_ = 0.0;
    pendingContact_ = false;
    pendingAirBefore_ = -1.0;
    airSince_ = -1.0;
    lastContactT_ = 0.0;
    gWindowContact_ = -1;
    ringHead_ = 0;
    ringCount_ = 0;
    havePrev_ = false;
    lastT_ = -1.0;
  }

  ringPush(f.timeSec, f.vsFpm, f.onGround);

  // Advance / close the open peak-G window.
  if (state_ == State::Touchdown && gWindowContact_ >= 0) {
    if (f.timeSec <= gWindowEnd_ + kEps) updateGWindow(f);
    if (f.timeSec >= gWindowEnd_ - kEps) closeGWindow(ev, true);
  }

  switch (state_) {
    case State::Grounded:
    case State::Armed:
    case State::Approach: {
      if (f.onGround) {
        airborneSince_ = -1.0;
        maxAgl_ = 0.0;
        airSince_ = -1.0;

        if (state_ == State::Grounded) {
          pendingContact_ = false;
          break;
        }

        // Candidate contact: capture the first on-ground frame, wait for debounce.
        if (!pendingContact_) {
          pendingContact_ = true;
          pendingFrame_ = f;
          pendingContactT_ = f.timeSec;
          pendingLatchBefore_ = havePrev_ ? prev_.touchdownFpm : 0.0;
          pendingGPeak_ = f.gForce;
          pendingAccelPeak_ = f.accelBodyY;
          pendingAirBefore_ = -1.0;
        } else {
          if (f.gForce > pendingGPeak_) pendingGPeak_ = f.gForce;
          if (f.accelBodyY > pendingAccelPeak_) pendingAccelPeak_ = f.accelBodyY;
        }

        if (f.timeSec - pendingContactT_ >= cfg_.contactDebounceSec - kEps) {
          beginFirstContact(ev);
        }
      } else {
        // Lift-off before debounce completes cancels a candidate contact.
        pendingContact_ = false;

        if (airborneSince_ < 0.0) {
          airborneSince_ = f.timeSec;
          maxAgl_ = f.aglFt;
        } else if (f.aglFt > maxAgl_) {
          maxAgl_ = f.aglFt;
        }
        const double airTime = f.timeSec - airborneSince_;
        const bool armed = airTime >= cfg_.armAirborneSec - kEps && maxAgl_ >= cfg_.armAglFt - kEps;

        if (state_ == State::Grounded) {
          if (armed) state_ = State::Armed;
        }
        if (state_ == State::Armed) {
          const bool descending = f.vsFpm > 0.0;
          if (armed && f.aglFt <= cfg_.approachAglFt + kEps && descending &&
              f.iasKt > cfg_.approachMinIasKt) {
            state_ = State::Approach;
            ev.approachStarted = true;
          }
        } else if (state_ == State::Approach) {
          if (f.vsFpm <= -cfg_.goAroundClimbFpm && f.aglFt > cfg_.goAroundMinAglFt) {
            state_ = State::Armed;
            ev.approachEnded = true;
          }
        }
      }
      break;
    }

    case State::Touchdown: {
      if (f.onGround) {
        if (!pendingContact_) {
          if (airSince_ >= 0.0) {
            // First on-ground frame after an airborne interval.
            pendingContact_ = true;
            pendingFrame_ = f;
            pendingContactT_ = f.timeSec;
            pendingLatchBefore_ = havePrev_ ? prev_.touchdownFpm : 0.0;
            pendingGPeak_ = f.gForce;
            pendingAccelPeak_ = f.accelBodyY;
            pendingAirBefore_ = f.timeSec - airSince_;
            airSince_ = -1.0;
          }
        } else {
          if (f.gForce > pendingGPeak_) pendingGPeak_ = f.gForce;
          if (f.accelBodyY > pendingAccelPeak_) pendingAccelPeak_ = f.accelBodyY;
        }

        if (pendingContact_ &&
            f.timeSec - pendingContactT_ >= cfg_.contactDebounceSec - kEps) {
          if (pendingAirBefore_ >= cfg_.bounceMinAirSec - kEps) {
            beginBounce(ev);
          } else {
            // Sub-threshold wheel hop: remain in the same landing.
            pendingContact_ = false;
            pendingAirBefore_ = -1.0;
          }
        }

        // Finalize once the aircraft has stayed on the ground, without a new
        // bounce contact, for the configured hold time.
        if (state_ == State::Touchdown && !pendingContact_ &&
            f.timeSec - lastContactT_ >= cfg_.finalGroundHoldSec - kEps) {
          gWindowContact_ = -1;
          updateDerived();
          ev.finalized = true;
          state_ = State::Grounded;
          airborneSince_ = -1.0;
          maxAgl_ = 0.0;
          airSince_ = -1.0;
          lastContactT_ = 0.0;
          pendingAirBefore_ = -1.0;
        }
      } else {
        if (airSince_ < 0.0) {
          airSince_ = f.timeSec;
          pendingContact_ = false;
          pendingAirBefore_ = -1.0;
        }
        const double airTime = f.timeSec - airSince_;

        const bool climbing = f.aglFt >= cfg_.touchAndGoAglFt - kEps ||
                              f.vsFpm <= -cfg_.touchAndGoClimbFpm + kEps;
        if (airTime >= cfg_.touchAndGoAirSec - kEps && climbing) {
          ev.discarded = true;
          ev.touchAndGo = true;
          ev.discardReason = "touch_and_go";
          result_ = LandingResult{};
          gWindowContact_ = -1;
          state_ = State::Armed;
          airborneSince_ = f.timeSec;
          maxAgl_ = f.aglFt;
          airSince_ = -1.0;
          pendingContact_ = false;
        } else if (airTime >= cfg_.bounceWindowSec - kEps) {
          ev.discarded = true;
          ev.touchAndGo = false;
          ev.discardReason = "go_around";
          result_ = LandingResult{};
          gWindowContact_ = -1;
          state_ = State::Armed;
          airborneSince_ = f.timeSec;
          maxAgl_ = f.aglFt;
          airSince_ = -1.0;
          pendingContact_ = false;
        }
      }
      break;
    }
  }

  prev_ = f;
  lastT_ = f.timeSec;
  havePrev_ = true;
  return ev;
}

Events Detector::reset(const char* reason) {
  Events ev;
  if (state_ == State::Approach) ev.approachEnded = true;
  if (state_ == State::Touchdown) {
    ev.discarded = true;
    ev.discardReason = reason;
  }
  state_ = State::Grounded;
  havePrev_ = false;
  prev_ = Frame{};
  lastT_ = -1.0;
  airborneSince_ = -1.0;
  maxAgl_ = 0.0;
  pendingContact_ = false;
  pendingAirBefore_ = -1.0;
  airSince_ = -1.0;
  lastContactT_ = 0.0;
  gWindowContact_ = -1;
  gWindowEnd_ = 0.0;
  result_ = LandingResult{};
  ringHead_ = 0;
  ringCount_ = 0;
  return ev;
}

}  // namespace la
