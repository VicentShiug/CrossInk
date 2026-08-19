#pragma once

#include "activities/Activity.h"
#include "activities/ScreenTransitionRefresh.h"

// Manual NTP resync action. Settings mode reports success/failure and waits for
// Back. Shortcut mode returns silently on success and keeps errors visible. If
// WiFi is not connected yet, it reuses WifiSelectionActivity in the requested
// mode.
class ClockSyncActivity final : public Activity {
 public:
  static constexpr const char* NAME = "ClockSync";
  enum class Mode : uint8_t { InteractiveSettings, KnownNetworksShortcut };

  explicit ClockSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                             Mode mode = Mode::InteractiveSettings, bool useReaderButtonHints = false)
      : Activity(NAME, renderer, mappedInput), mode(mode), useReaderButtonHints(useReaderButtonHints) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return state == SYNCING; }
  void render(RenderLock&&) override;

 private:
  enum State { SYNCING, SUCCESS, NO_WIFI, FAILED };
  State state = SYNCING;
  ScreenTransitionRefresh screenTransitionRefresh;
  char syncedTime[16] = {0};
  bool shouldTearDownWifiOnExit = false;
  const Mode mode;
  const bool useReaderButtonHints;

  void runSync();
  void launchWifiSelection();
  void onWifiSelectionComplete(bool connected);
  void tearDownOwnedWifi();
  void finishWithResult();
};
