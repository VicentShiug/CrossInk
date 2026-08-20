#include "ClockSyncActivity.h"

#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <cstdio>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "WifiCredentialStore.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/reader/GlobalReadingStats.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"

void ClockSyncActivity::onEnter() {
  Activity::onEnter();
  mappedInput.setReaderTouchscreenOverride(true);
  sdFontSystem.releaseLoadedFont(renderer);
  syncedTime[0] = '\0';
  state = SYNCING;

  if (!halClock.isAvailable() && !halClock.hasHardwareRtc()) {
    // If we get here, it means we have no hardware RTC, but we DO have WiFi,
    // so we can still sync the ESP32 system clock via NTP.
    // So we don't abort.
  }

  if (WiFi.status() == WL_CONNECTED) {
    requestUpdate();
    return;
  }

  if (mode == Mode::KnownNetworksShortcut && WIFI_STORE.getCredentialCount() == 0) {
    LOG_INF("CLK", "Clock sync shortcut requested without saved WiFi credentials");
    state = NO_WIFI;
    requestUpdate();
    return;
  }

  shouldTearDownWifiOnExit = true;
  launchWifiSelection();
}

void ClockSyncActivity::onExit() {
  mappedInput.setReaderTouchscreenOverride(false);
  Activity::onExit();

  tearDownOwnedWifi();
}

void ClockSyncActivity::tearDownOwnedWifi() {
  if (shouldTearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    WiFi.mode(WIFI_OFF);
  }
  shouldTearDownWifiOnExit = false;
}

void ClockSyncActivity::finishWithResult() {
  ActivityResult result;
  result.isCancelled = state != SUCCESS;
  setResult(std::move(result));
  finish();
}

void ClockSyncActivity::launchWifiSelection() {
  LOG_INF("CLK", "Manual sync requested without WiFi, launching WiFi selection");
  const auto wifiMode = mode == Mode::KnownNetworksShortcut ? WifiSelectionActivity::Mode::KnownNetworksOnly
                                                             : WifiSelectionActivity::Mode::Interactive;
  auto wifiSelection = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput, true, useReaderButtonHints,
                                                                 wifiMode, false);
  if (!wifiSelection) {
    LOG_ERR("CLK", "OOM: WiFi selection for clock sync");
    state = FAILED;
    tearDownOwnedWifi();
    requestUpdate();
    return;
  }
  startActivityForResult(std::move(wifiSelection),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void ClockSyncActivity::onWifiSelectionComplete(const bool connected) {
  if (!connected) {
    LOG_INF("CLK", "WiFi selection cancelled before manual clock sync");
    if (mode == Mode::KnownNetworksShortcut) {
      state = NO_WIFI;
      tearDownOwnedWifi();
      requestUpdate();
    } else {
      finish();
    }
    return;
  }

  state = SYNCING;
  requestUpdate();
}

void ClockSyncActivity::runSync() {
  if (WiFi.status() != WL_CONNECTED) {
    LOG_INF("CLK", "Manual sync requested but WiFi is not connected after selection");
    state = NO_WIFI;
    tearDownOwnedWifi();
    requestUpdate();
    return;
  }

  const bool ok = halClock.hasHardwareRtc() ? halClock.syncFromNTP() : halClock.syncOnlySystemTimeFromNTP();
  if (!ok) {
    state = FAILED;
    tearDownOwnedWifi();
    requestUpdate();
    return;
  }

  // Mark as synced so the auto-sync hook stops firing on future WiFi connects.
  SETTINGS.clockHasBeenSynced = 1;
  SETTINGS.clockDateHasBeenSynced = 1;
  SETTINGS.saveToFile();

  ReadingStatsDateTime syncedLocalDateTime;
  if (getCurrentPreciseLocalReadingStatsDateTime(syncedLocalDateTime)) {
    activityManager.notifyClockSynchronized(
        readingStatsDayIndex(syncedLocalDateTime.date),
        static_cast<uint32_t>(syncedLocalDateTime.hour) * 3600u +
            static_cast<uint32_t>(syncedLocalDateTime.minute) * 60u + syncedLocalDateTime.second);
    GlobalReadingStats stats = GlobalReadingStats::load();
    stats.rebaseDailyReadingToDate(syncedLocalDateTime.date);
    stats.save();
  } else {
    LOG_ERR("CLK", "NTP sync succeeded but the synchronized local date/time could not be read");
  }

  // Read the freshly synced time back for the user-facing confirmation.
  char buf[9];
  if (halClock.formatTime(buf, sizeof(buf), SETTINGS.clockUtcOffsetQ, SETTINGS.clockFormat == 1)) {
    snprintf(syncedTime, sizeof(syncedTime), "%s", buf);
  }
  state = SUCCESS;
  tearDownOwnedWifi();
  if (mode == Mode::KnownNetworksShortcut) {
    finishWithResult();
    return;
  }
  requestUpdate();
}

void ClockSyncActivity::loop() {
  if (state == SYNCING) {
    // First-tick: render the "Syncing..." screen, then perform the (blocking) sync.
    // requestUpdateAndWait below forces the render before we block on WiFi.
    requestUpdateAndWait();
    runSync();
    return;
  }

  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    finishWithResult();
    return;
  }

  int x = 0;
  int y = 0;
  // Finish on release so a held Back button cannot trigger the reader's
  // configured long-press action after this overlay is popped.
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finishWithResult();
    return;
  }
  if (mappedInput.wasScreenTapped(x, y)) {
    finishWithResult();
  }
}

void ClockSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();

  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, tr(STR_CLOCK_SYNC), false);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_CLOCK_SYNC));
  }

  const int midY = pageHeight / 2;

  switch (state) {
    case SYNCING:
      renderer.drawCenteredText(UI_12_FONT_ID, midY, tr(STR_CLOCK_SYNCING));
      break;
    case SUCCESS: {
      renderer.drawCenteredText(UI_12_FONT_ID, midY - 20, tr(STR_CLOCK_SYNC_OK), true, EpdFontFamily::BOLD);
      if (syncedTime[0] != '\0') {
        // Sized for the longest translated label plus a 12-hour time. UTF-8
        // translations can use multiple bytes per displayed character.
        char line[64];
        snprintf(line, sizeof(line), "%s %s", tr(STR_CURRENT_TIME), syncedTime);
        renderer.drawCenteredText(UI_10_FONT_ID, midY + 10, line);
      }
      break;
    }
    case NO_WIFI:
      renderer.drawCenteredText(UI_12_FONT_ID, midY - 20, tr(STR_CLOCK_SYNC_NO_WIFI), true, EpdFontFamily::BOLD);
      renderer.drawCenteredText(UI_10_FONT_ID, midY + 10, tr(STR_CLOCK_SYNC_NO_WIFI_HINT));
      break;
    case FAILED:
      renderer.drawCenteredText(UI_12_FONT_ID, midY - 20, tr(STR_CLOCK_SYNC_FAIL), true, EpdFontFamily::BOLD);
      renderer.drawCenteredText(UI_10_FONT_ID, midY + 10, tr(STR_CHECK_SERIAL_OUTPUT));
      break;
  }

  if (state != SYNCING) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, useReaderButtonHints);
  }

  renderer.displayBuffer(screenTransitionRefresh.modeFor(static_cast<uint8_t>(state)));
}
