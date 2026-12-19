#pragma once

#include "esphome/core/automation.h"
#include "esphome/core/version.h"
#include "switch2.h"

namespace esphome {
namespace switch2 {

// ESPHome 2025.11 switched Action::play / Condition::check to const-ref arguments.
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2025, 11, 0)
#define SWITCH2_ARGS const Ts &...x
#else
#define SWITCH2_ARGS Ts... x
#endif

// Thin named subclasses so codegen can declare trigger ids; wiring is in __init__.py.
class CaptureTrigger : public Trigger<std::string> {};
class CaptureTimeoutTrigger : public Trigger<> {};
class WakeStartTrigger : public Trigger<> {};
class WakeSentTrigger : public Trigger<> {};

template<typename... Ts> class WakeAction : public Action<Ts...> {
 public:
  explicit WakeAction(Switch2Beacon *parent) : parent_(parent) {}
  void play(SWITCH2_ARGS) override { this->parent_->wake(); }

 protected:
  Switch2Beacon *parent_;
};

template<typename... Ts> class StartCaptureAction : public Action<Ts...> {
 public:
  explicit StartCaptureAction(Switch2Beacon *parent) : parent_(parent) {}
  void play(SWITCH2_ARGS) override { this->parent_->start_capture(); }

 protected:
  Switch2Beacon *parent_;
};

template<typename... Ts> class StopCaptureAction : public Action<Ts...> {
 public:
  explicit StopCaptureAction(Switch2Beacon *parent) : parent_(parent) {}
  void play(SWITCH2_ARGS) override { this->parent_->stop_capture(); }

 protected:
  Switch2Beacon *parent_;
};

template<typename... Ts> class ClearAction : public Action<Ts...> {
 public:
  explicit ClearAction(Switch2Beacon *parent) : parent_(parent) {}
  void play(SWITCH2_ARGS) override { this->parent_->clear(); }

 protected:
  Switch2Beacon *parent_;
};

template<typename... Ts> class IsReadyCondition : public Condition<Ts...> {
 public:
  explicit IsReadyCondition(Switch2Beacon *parent) : parent_(parent) {}
  bool check(SWITCH2_ARGS) override { return this->parent_->is_ready(); }

 protected:
  Switch2Beacon *parent_;
};

template<typename... Ts> class IsCapturingCondition : public Condition<Ts...> {
 public:
  explicit IsCapturingCondition(Switch2Beacon *parent) : parent_(parent) {}
  bool check(SWITCH2_ARGS) override { return this->parent_->is_capturing(); }

 protected:
  Switch2Beacon *parent_;
};

#undef SWITCH2_ARGS

}  // namespace switch2
}  // namespace esphome
