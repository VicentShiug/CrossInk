#pragma once

#include <Arduino.h>
#include <Rtc.h>

class HalClock;
extern HalClock halClock;  // Singleton

class HalClock {
  bool _available = false;
  bool _systemTimeSynced = false;
  mutable Rtc _sdkRtc;
  mutable uint8_t _cachedHour = 0;
  mutable uint8_t _cachedMinute = 0;
  mutable uint16_t _cachedYear = 2000;
  mutable uint8_t _cachedMonth = 1;
  mutable uint8_t _cachedDay = 1;
  mutable bool _hasCachedTime = false;
  mutable bool _hasCachedDate = false;
  mutable unsigned long _lastPollMs = 0;

  static constexpr unsigned long CLOCK_POLL_MS = 10000;  // 10 seconds

 public:
  enum DateFormat : uint8_t {
    MONTH_DAY_YEAR_LONG = 0,
    DAY_MONTH_YEAR_LONG = 1,
    MONTH_DAY_YEAR_NUMERIC = 2,
    DAY_MONTH_YEAR_NUMERIC = 3,
    YEAR_MONTH_DAY_NUMERIC = 4,
    MONTH_DAY_NUMERIC = 5,
    DAY_MONTH_NUMERIC = 6,
    MONTH_DAY_LONG = 7,
    DAY_MONTH_LONG = 8,
    DATE_FORMAT_COUNT
  };

  // Call after BoardConfig has selected the active device.
  void begin();

  // True if a trusted time source is present: either a hardware RTC chip or an
  // NTP-synchronized system clock. UI, reading stats, and settings call sites
  // use this to decide whether to show the clock and record daily stats.
  bool isAvailable() const { return _available || _systemTimeSynced; }

  // True only if the device has a physical RTC chip. Used by syncFromNTP()
  // which needs to write to the RTC hardware, and by callers that need to
  // distinguish between a persistent clock and a volatile NTP-only clock.
  bool hasHardwareRtc() const { return _available; }

  // Mark the ESP32 system clock as trusted after a successful NTP sync on
  // devices without a hardware RTC. After this call, isAvailable() returns
  // true and getTime/getDate/getPreciseDateTime read from time() instead.
  // The flag is volatile (lost on deep sleep / reset).
  void markSystemTimeSynced();

  // Get current hour (0-23) and minute (0-59).
  // Returns false if RTC is not available.
  bool getTime(uint8_t& hour, uint8_t& minute) const;

  // Format time into a caller-provided buffer.
  // 24h mode produces "HH:MM" (needs >=6 bytes); 12h mode produces "H:MM AM"/"HH:MM PM" (needs >=9 bytes).
  // utcOffsetQuarterHoursBiased: biased quarter-hour offset (48 = UTC+0, 0 = UTC-12, 104 = UTC+14).
  // use12Hour: when true, format as 12-hour clock with AM/PM suffix.
  // Returns false if RTC is not available.
  bool formatTime(char* buf, size_t bufSize, uint8_t utcOffsetQuarterHoursBiased = 48, bool use12Hour = false) const;

  // Returns the raw RTC date/time before any user-configured timezone offset is applied.
  // The RTC is synced in UTC, so callers that need wall-clock local time should apply SETTINGS.clockUtcOffsetQ.
  bool getDateTime(uint16_t& year, uint8_t& month, uint8_t& day, uint8_t& hour, uint8_t& minute) const {
    return getDate(year, month, day, hour, minute);
  }

  // Reads the RTC directly, including seconds. Reading Stats uses this only in
  // date-sensitive cold paths (page-interval boundaries and clock sync),
  // keeping midnight boundaries exact without continuous polling.
  bool getPreciseDateTime(uint16_t& year, uint8_t& month, uint8_t& day, uint8_t& hour, uint8_t& minute,
                          uint8_t& second) const;

  // Format date into a caller-provided buffer using the requested display format.
  // utcOffsetQuarterHoursBiased matches formatTime so the date rolls over at local midnight.
  // Returns false if RTC is not available or the RTC date is invalid.
  bool formatDate(char* buf, size_t bufSize, uint8_t utcOffsetQuarterHoursBiased = 48,
                  DateFormat dateFormat = MONTH_DAY_YEAR_LONG, char numericSeparator = '/') const;

  // Sync the RTC from an NTP server. Requires WiFi to be connected and a
  // hardware RTC chip. Blocks for up to ~5s while waiting for SNTP response.
  // Returns true if the RTC was successfully updated.
  //
  // Debouncing (skip if already synced once) is enforced by the caller, not here,
  // so the HAL stays free of any app-layer settings dependency.
  bool syncFromNTP();

  // Sync the ESP32 system clock without requiring a hardware RTC chip.
  // On success, also calls markSystemTimeSynced() so isAvailable() returns
  // true and subsequent getTime/getDate calls use the system clock.
  bool syncOnlySystemTimeFromNTP();

  // Sync the ESP32 system clock (internal, used by both syncFromNTP and
  // syncOnlySystemTimeFromNTP).
  bool syncSystemTimeFromNTP();

 private:
  // Reads date/time from the system clock (time() POSIX). Used as fallback
  // when the system clock has been NTP-synced but no hardware RTC is present.
  bool getSystemDateTime(uint16_t& year, uint8_t& month, uint8_t& day, uint8_t& hour, uint8_t& minute) const;
  bool getSystemPreciseDateTime(uint16_t& year, uint8_t& month, uint8_t& day, uint8_t& hour, uint8_t& minute,
                                uint8_t& second) const;

  bool getDate(uint16_t& year, uint8_t& month, uint8_t& day, uint8_t& hour, uint8_t& minute) const;
  bool writeDateTimeToRTC(uint16_t year, uint8_t month, uint8_t day, uint8_t weekday, uint8_t hour, uint8_t minute,
                          uint8_t second);
};
