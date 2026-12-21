// C ABI time(3) / clock_* implemented with C++26 classes.
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string_view>
#include <syscall.h>
#include <time.h>
#include <unistd.h>
#if defined(__DAVECC_DAVEOS__)
#include <davecc_daveos_syscalls.h>
#include <pthread.h>
#include <vdso_daveos.h>
#endif

namespace davecc::libc::time {

constexpr size_t kZoneNameCapacity = 256;
constexpr size_t kZoneAbbrevCapacity = 16;

struct TimeZoneSysInfo {
  int64_t begin_seconds;
  int64_t end_seconds;
  int32_t offset_seconds;
  uint32_t flags;
  uint32_t reserved;
};

struct TimeZoneSysInfoRequest {
  uint64_t seconds_address;
  uint64_t result_address;
  uint64_t abbreviation_address;
  uint32_t abbreviation_capacity;
  uint32_t reserved;
};

#if defined(__DAVECC_HAS_TLS_THREAD_ERRNO__)
thread_local char g_local_zone_abbrev[kZoneAbbrevCapacity];
#else
char g_local_zone_abbrev[kZoneAbbrevCapacity];
#endif

enum class Pad : char { Zero = '0', Space = ' ' };

class CivilCalendar {
 public:
  [[nodiscard]] static constexpr int64_t days_from_civil(int64_t year,
                                                         unsigned month,
                                                         unsigned day) {
    year -= month <= 2;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const unsigned year_of_era = static_cast<unsigned>(year - era * 400);
    const int adjusted_month =
        static_cast<int>(month) + (month > 2 ? -3 : 9);
    const unsigned day_of_year = static_cast<unsigned>(
        (static_cast<int64_t>(153) * adjusted_month + 2) / 5 + day - 1);
    const int64_t day_of_era =
        static_cast<int64_t>(year_of_era) * 365 + year_of_era / 4 -
        year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
  }

  [[nodiscard]] static int broken_down(int64_t seconds, struct tm* result) {
    int64_t days = seconds / 86400;
    int64_t remainder = seconds % 86400;
    if (remainder < 0) {
      remainder += 86400;
      --days;
    }

    const int64_t adjusted_days = days + 719468;
    const int64_t era =
        (adjusted_days >= 0 ? adjusted_days : adjusted_days - 146096) /
        146097;
    const int64_t day_of_era = adjusted_days - era * 146097;
    const int64_t year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36524 -
         day_of_era / 146096) /
        365;
    int64_t year = year_of_era + era * 400;
    const int64_t day_of_year =
        day_of_era -
        (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const int64_t month_prime = (5 * day_of_year + 2) / 153;
    const unsigned day = static_cast<unsigned>(
        day_of_year - (153 * month_prime + 2) / 5 + 1);
    const unsigned month = static_cast<unsigned>(
        month_prime < 10 ? month_prime + 3 : month_prime - 9);
    year += month <= 2;

    const int64_t tm_year = year - 1900;
    if (static_cast<int64_t>(static_cast<int>(tm_year)) != tm_year) {
      errno = EOVERFLOW;
      return -1;
    }

    result->tm_sec = static_cast<int>(remainder % 60);
    result->tm_min = static_cast<int>((remainder / 60) % 60);
    result->tm_hour = static_cast<int>(remainder / 3600);
    result->tm_mday = static_cast<int>(day);
    result->tm_mon = static_cast<int>(month) - 1;
    result->tm_year = static_cast<int>(tm_year);
    int64_t week_day = (days + 4) % 7;
    if (week_day < 0) {
      week_day += 7;
    }
    result->tm_wday = static_cast<int>(week_day);
    result->tm_yday =
        static_cast<int>(days - days_from_civil(year, 1, 1));
    return 0;
  }
};

class PosixClock {
 public:
  [[nodiscard]] static int timespec_get(struct timespec* result, int base) {
    if (base != TIME_UTC || result == nullptr) {
      return 0;
    }

    int64_t microseconds = 0;
#if defined(__DAVECC_NATIVE_LINUX__)
#if defined(__risc_v__) && defined(__ILP32__)
    int64_t native_time[2];
    if (syscall(SYS_clock_gettime64, 0, native_time) < 0) {
      return 0;
    }
    if (static_cast<time_t>(native_time[0]) != native_time[0] ||
        static_cast<long>(native_time[1]) != native_time[1]) {
      return 0;
    }
    result->tv_sec = static_cast<time_t>(native_time[0]);
    result->tv_nsec = static_cast<long>(native_time[1]);
#else
    struct timespec native_time;
    if (syscall(SYS_clock_gettime, 0, &native_time) < 0) {
      return 0;
    }
    result->tv_sec = native_time.tv_sec;
    result->tv_nsec = native_time.tv_nsec;
#endif
    return TIME_UTC;
#elif defined(__DAVECC_HAS_HOST_CLOCK__)
    if (syscall(SYS_REALTIME_TIME, &microseconds) != 0) {
      return 0;
    }
#else
    microseconds = static_cast<int64_t>(::time(nullptr)) * 1000000;
#endif
    int64_t seconds = microseconds / 1000000;
    int64_t remainder = microseconds % 1000000;
    if (remainder < 0) {
      remainder += 1000000;
      --seconds;
    }
    result->tv_sec = static_cast<time_t>(seconds);
    if (static_cast<int64_t>(result->tv_sec) != seconds) {
      return 0;
    }
    result->tv_nsec = static_cast<long>(remainder * 1000);
    return TIME_UTC;
  }

  [[nodiscard]] static int timespec_getres(struct timespec* result, int base) {
    if (base != TIME_UTC) {
      return 0;
    }
    if (result != nullptr) {
#if defined(__DAVECC_DAVEOS__)
      result->tv_sec = 0;
      result->tv_nsec = 1;
#elif defined(__DAVECC_HAS_HOST_CLOCK__)
      result->tv_sec = 0;
      result->tv_nsec = 1000;
#else
      result->tv_sec = 1;
      result->tv_nsec = 0;
#endif
    }
    return TIME_UTC;
  }

#if !defined(__DAVECC_NATIVE_DARWIN__)
  [[nodiscard]] static int gettime(clockid_t clock_id, struct timespec* result) {
    if (result == nullptr) {
      errno = EFAULT;
      return -1;
    }
#if defined(__DAVECC_DAVEOS__)
    {
      const int host_rc = __daveos_host_clock_gettime(clock_id, result);
      if (host_rc <= 0) {
        if (host_rc < 0) {
          errno = -host_rc;
          return -1;
        }
        return 0;
      }
    }
    {
      const int vdso_rc = __daveos_vdso_clock_gettime(clock_id, result);
      if (vdso_rc <= 0) {
        if (vdso_rc < 0) {
          errno = -vdso_rc;
          return -1;
        }
        return 0;
      }
    }
    const long syscall_result = syscall(SYS_clock_gettime, clock_id, result);
    if (syscall_result < 0) {
      errno = EINVAL;
      return -1;
    }
    return 0;
#elif defined(__DAVECC_NATIVE_LINUX__)
    const long syscall_result = syscall(SYS_clock_gettime, clock_id, result);
    if (syscall_result < 0) {
      errno = static_cast<int>(-syscall_result);
      return -1;
    }
    return 0;
#elif defined(__DAVECC_HAS_HOST_CLOCK__)
    int64_t microseconds = 0;
    const int request = clock_id == CLOCK_MONOTONIC ? SYS_MONOTONIC_TIME
                                                    : SYS_REALTIME_TIME;
    if ((clock_id != CLOCK_REALTIME && clock_id != CLOCK_MONOTONIC) ||
        syscall(request, &microseconds) != 0) {
      errno = EINVAL;
      return -1;
    }
    result->tv_sec = static_cast<time_t>(microseconds / 1000000);
    result->tv_nsec =
        static_cast<long>((microseconds % 1000000) * 1000);
    return 0;
#else
    if (clock_id == CLOCK_REALTIME &&
        timespec_get(result, TIME_UTC) == TIME_UTC) {
      return 0;
    }
    errno = EINVAL;
    return -1;
#endif
  }

  [[nodiscard]] static int settime(clockid_t clock_id,
                                   const struct timespec* tp) {
    if (tp == nullptr) {
      errno = EFAULT;
      return -1;
    }
    if (tp->tv_nsec < 0 || tp->tv_nsec >= 1000000000L) {
      errno = EINVAL;
      return -1;
    }
#if defined(__DAVECC_DAVEOS__) || defined(__DAVECC_NATIVE_LINUX__)
    const long syscall_result = syscall(SYS_clock_settime, clock_id, tp);
    if (syscall_result < 0) {
      errno = static_cast<int>(-syscall_result);
      return -1;
    }
    return 0;
#else
    (void)clock_id;
    errno = ENOSYS;
    return -1;
#endif
  }

  [[nodiscard]] static int getres(clockid_t clock_id, struct timespec* result) {
#if defined(__DAVECC_DAVEOS__)
    {
      const int host_rc = __daveos_host_clock_getres(clock_id, result);
      if (host_rc <= 0) {
        if (host_rc < 0) {
          errno = -host_rc;
          return -1;
        }
        return 0;
      }
    }
    {
      const int vdso_rc = __daveos_vdso_clock_getres(clock_id, result);
      if (vdso_rc <= 0) {
        if (vdso_rc < 0) {
          errno = -vdso_rc;
          return -1;
        }
        return 0;
      }
    }
    const long syscall_result = syscall(SYS_clock_getres, clock_id, result);
    if (syscall_result < 0) {
      errno = EINVAL;
      return -1;
    }
    return 0;
#elif defined(__DAVECC_NATIVE_LINUX__) && defined(SYS_clock_getres)
    const long syscall_result = syscall(SYS_clock_getres, clock_id, result);
    if (syscall_result < 0) {
      errno = static_cast<int>(-syscall_result);
      return -1;
    }
    return 0;
#else
    (void)clock_id;
    if (result != nullptr) {
      result->tv_sec = 0;
      result->tv_nsec = 1;
    }
    return 0;
#endif
  }

  [[nodiscard]] static int nanosleep(const struct timespec* requested,
                                     struct timespec* remaining) {
    if (requested == nullptr || requested->tv_sec < 0 ||
        requested->tv_nsec < 0 || requested->tv_nsec >= 1000000000L) {
      errno = EINVAL;
      return -1;
    }
#if defined(SYS_nanosleep)
#if defined(__DAVECC_DAVEOS__)
    pthread_testcancel();
#endif
    const long syscall_result =
        syscall(SYS_nanosleep, requested, remaining);
#if defined(__DAVECC_DAVEOS__)
    pthread_testcancel();
#endif
    if (syscall_result < 0) {
      errno = static_cast<int>(-syscall_result);
      return -1;
    }
    return 0;
#else
    (void)remaining;
    errno = ENOSYS;
    return -1;
#endif
  }

  [[nodiscard]] static int usleep(useconds_t microseconds) {
    struct timespec requested;
    requested.tv_sec = static_cast<time_t>(microseconds / 1000000u);
    requested.tv_nsec =
        static_cast<long>(microseconds % 1000000u) * 1000L;
    return nanosleep(&requested, nullptr);
  }
#endif
};

class TimeZone {
 public:
#if defined(__DAVECC_HAS_HOST_TZDB__)
  [[nodiscard]] static int read_sys_info(const char* zone_name, int64_t seconds,
                                         TimeZoneSysInfo* info,
                                         char* abbreviation,
                                         size_t abbreviation_capacity) {
#if defined(__6502__)
    return static_cast<int>(syscall(SYS_TZDB_SYS_INFO, zone_name, &seconds,
                                    info, abbreviation,
                                    abbreviation_capacity));
#else
    TimeZoneSysInfoRequest request = {
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&seconds)),
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(info)),
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(abbreviation)),
        static_cast<uint32_t>(abbreviation_capacity),
        0};
    return static_cast<int>(syscall(SYS_TZDB_SYS_INFO, zone_name, &request));
#endif
  }
#endif

  [[nodiscard]] static struct tm* gmtime_r(const time_t* time_point,
                                          struct tm* result) {
    if (CivilCalendar::broken_down(static_cast<int64_t>(*time_point),
                                   result) != 0) {
      return nullptr;
    }
    result->tm_isdst = 0;
    result->tm_gmtoff = 0;
    result->tm_zone = "UTC";
    return result;
  }

  [[nodiscard]] static struct tm* localtime_r(const time_t* time_point,
                                             struct tm* result) {
#if defined(__DAVECC_HAS_HOST_TZDB__)
    char zone_name[kZoneNameCapacity];
    if (syscall(SYS_TZDB_CURRENT_ZONE, zone_name, sizeof(zone_name)) < 0) {
      return gmtime_r(time_point, result);
    }

    TimeZoneSysInfo info{};
    if (read_sys_info(zone_name, static_cast<int64_t>(*time_point), &info,
                      g_local_zone_abbrev, sizeof(g_local_zone_abbrev)) < 0) {
      return gmtime_r(time_point, result);
    }

    int64_t seconds = static_cast<int64_t>(*time_point);
    const int64_t maximum =
        static_cast<int64_t>(~(static_cast<uint64_t>(0)) >> 1);
    const int64_t minimum = -maximum - 1;
    if ((info.offset_seconds > 0 &&
         seconds > maximum - info.offset_seconds) ||
        (info.offset_seconds < 0 &&
         seconds < minimum - info.offset_seconds)) {
      errno = EOVERFLOW;
      return nullptr;
    }
    seconds += info.offset_seconds;
    if (CivilCalendar::broken_down(seconds, result) != 0) {
      return nullptr;
    }
    result->tm_isdst = (info.flags & 1u) != 0;
    result->tm_gmtoff = info.offset_seconds;
    result->tm_zone = g_local_zone_abbrev;
    return result;
#else
    return gmtime_r(time_point, result);
#endif
  }
};

class CivilFormat {
 public:
  [[nodiscard]] static bool append_text(std::span<char> output, size_t& length,
                                        std::string_view text) {
    for (char c : text) {
      if (length + 1 >= output.size()) {
        return false;
      }
      output[length++] = c;
    }
    return true;
  }

  [[nodiscard]] static bool append_number(std::span<char> output,
                                          size_t& length, int value, int width,
                                          Pad padding) {
    char buffer[32];
    int used = 0;
    const bool negative = value < 0;
    unsigned magnitude = negative
                             ? static_cast<unsigned>(-(value + 1)) + 1
                             : static_cast<unsigned>(value);
    do {
      buffer[used++] = static_cast<char>('0' + magnitude % 10);
      magnitude /= 10;
    } while (magnitude != 0);
    if (negative) {
      buffer[used++] = '-';
    }
    while (used < width) {
      buffer[used++] = static_cast<char>(padding);
    }
    while (used != 0) {
      if (length + 1 >= output.size()) {
        return false;
      }
      output[length++] = buffer[--used];
    }
    return true;
  }

  [[nodiscard]] static char* asctime_r(const struct tm* value, char* buffer) {
    static constexpr const char* kWeekDays[] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static constexpr const char* kMonths[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (value == nullptr || buffer == nullptr || value->tm_wday < 0 ||
        value->tm_wday >= 7 || value->tm_mon < 0 || value->tm_mon >= 12) {
      errno = EINVAL;
      return nullptr;
    }
    const int written = std::snprintf(
        buffer, 26, "%s %s %2d %02d:%02d:%02d %d\n", kWeekDays[value->tm_wday],
        kMonths[value->tm_mon], value->tm_mday, value->tm_hour, value->tm_min,
        value->tm_sec, value->tm_year + 1900);
    if (written < 0 || written >= 26) {
      errno = EOVERFLOW;
      return nullptr;
    }
    return buffer;
  }

  [[nodiscard]] static size_t strftime(char* output, size_t capacity,
                                       const char* format,
                                       const struct tm* value) {
    static constexpr const char* kWeekDays[] = {
        "Sunday",   "Monday", "Tuesday",  "Wednesday",
        "Thursday", "Friday", "Saturday"};
    static constexpr const char* kMonths[] = {
        "January", "February", "March",     "April",   "May",      "June",
        "July",    "August",   "September", "October", "November", "December"};
    size_t length = 0;
    if (output == nullptr || format == nullptr || value == nullptr ||
        capacity == 0) {
      return 0;
    }
    const std::span<char> out{output, capacity};
    while (*format != '\0') {
      if (*format != '%') {
        if (length + 1 >= capacity) {
          return 0;
        }
        output[length++] = *format++;
        continue;
      }
      format++;
      const char conversion = *format++;
      if (conversion == '%') {
        if (length + 1 >= capacity) {
          return 0;
        }
        output[length++] = '%';
      } else if (conversion == 'Y') {
        if (!append_number(out, length, value->tm_year + 1900, 4, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'y') {
        if (!append_number(out, length, (value->tm_year + 1900) % 100, 2,
                           Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'C') {
        if (!append_number(out, length, (value->tm_year + 1900) / 100, 2,
                           Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'm') {
        if (!append_number(out, length, value->tm_mon + 1, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'd') {
        if (!append_number(out, length, value->tm_mday, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'e') {
        if (!append_number(out, length, value->tm_mday, 2, Pad::Space)) {
          return 0;
        }
      } else if (conversion == 'H') {
        if (!append_number(out, length, value->tm_hour, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'I') {
        int hour = value->tm_hour % 12;
        if (hour == 0) {
          hour = 12;
        }
        if (!append_number(out, length, hour, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'M') {
        if (!append_number(out, length, value->tm_min, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'S') {
        if (!append_number(out, length, value->tm_sec, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'j') {
        if (!append_number(out, length, value->tm_yday + 1, 3, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'w') {
        if (!append_number(out, length, value->tm_wday, 1, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'u') {
        const int day = value->tm_wday == 0 ? 7 : value->tm_wday;
        if (!append_number(out, length, day, 1, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'a' || conversion == 'A') {
        const char* text = value->tm_wday >= 0 && value->tm_wday < 7
                               ? kWeekDays[value->tm_wday]
                               : "?";
        if (conversion == 'a') {
          const char short_name[4] = {text[0], text[1], text[2], '\0'};
          if (!append_text(out, length, short_name)) {
            return 0;
          }
        } else if (!append_text(out, length, text)) {
          return 0;
        }
      } else if (conversion == 'b' || conversion == 'B' || conversion == 'h') {
        const char* text =
            value->tm_mon >= 0 && value->tm_mon < 12 ? kMonths[value->tm_mon]
                                                    : "?";
        if (conversion != 'B') {
          const char short_name[4] = {text[0], text[1], text[2], '\0'};
          if (!append_text(out, length, short_name)) {
            return 0;
          }
        } else if (!append_text(out, length, text)) {
          return 0;
        }
      } else if (conversion == 'p') {
        if (!append_text(out, length,
                         value->tm_hour < 12 ? "AM" : "PM")) {
          return 0;
        }
      } else if (conversion == 'n' || conversion == 't') {
        if (length + 1 >= capacity) {
          return 0;
        }
        output[length++] = conversion == 'n' ? '\n' : '\t';
      } else if (conversion == 'z') {
        int offset = static_cast<int>(value->tm_gmtoff);
        char sign = '+';
        if (offset < 0) {
          sign = '-';
          offset = -offset;
        }
        if (length + 1 >= capacity) {
          return 0;
        }
        output[length++] = sign;
        if (!append_number(out, length, offset / 3600, 2, Pad::Zero) ||
            !append_number(out, length, (offset / 60) % 60, 2, Pad::Zero)) {
          return 0;
        }
      } else if (conversion == 'Z') {
        if (!append_text(out, length,
                         value->tm_zone == nullptr ? "" : value->tm_zone)) {
          return 0;
        }
      } else if (conversion == 'F' || conversion == 'D' || conversion == 'R' ||
                 conversion == 'T') {
        const char* replacement = conversion == 'F'   ? "%Y-%m-%d"
                                  : conversion == 'D' ? "%m/%d/%y"
                                  : conversion == 'R' ? "%H:%M"
                                                      : "%H:%M:%S";
        char nested[32];
        const size_t nested_length =
            strftime(nested, sizeof(nested), replacement, value);
        if (nested_length == 0 || !append_text(out, length, nested)) {
          return 0;
        }
      } else {
        if (length + 2 >= capacity) {
          return 0;
        }
        output[length++] = '%';
        output[length++] = conversion;
      }
    }
    output[length] = '\0';
    return length;
  }

  [[nodiscard]] static const char* parse_number(const char* input, int width,
                                                int* out_value) {
    int value = 0;
    int digits = 0;
    while (digits < width && input[digits] >= '0' && input[digits] <= '9') {
      value = value * 10 + input[digits] - '0';
      digits++;
    }
    if (digits == 0) {
      return nullptr;
    }
    *out_value = value;
    return input + digits;
  }

  [[nodiscard]] static char* strptime(const char* input, const char* format,
                                      struct tm* value) {
    while (*format != '\0') {
      if (*format != '%') {
        if (*input++ != *format++) {
          return nullptr;
        }
        continue;
      }
      const char conversion = *++format;
      format++;
      if (conversion == '%') {
        if (*input++ != '%') {
          return nullptr;
        }
        continue;
      }
      const int width = conversion == 'Y' ? 4 : conversion == 'j' ? 3 : 2;
      int parsed = 0;
      const char* next = parse_number(input, width, &parsed);
      if (next == nullptr) {
        return nullptr;
      }
      if (conversion == 'Y') {
        value->tm_year = parsed - 1900;
      } else if (conversion == 'y') {
        value->tm_year = parsed + (parsed < 69 ? 100 : 0);
      } else if (conversion == 'm') {
        value->tm_mon = parsed - 1;
      } else if (conversion == 'd' || conversion == 'e') {
        value->tm_mday = parsed;
      } else if (conversion == 'H') {
        value->tm_hour = parsed;
      } else if (conversion == 'M') {
        value->tm_min = parsed;
      } else if (conversion == 'S') {
        value->tm_sec = parsed;
      } else if (conversion == 'j') {
        value->tm_yday = parsed - 1;
      } else {
        return nullptr;
      }
      input = next;
    }
    return const_cast<char*>(input);
  }
};

class CivilConvert {
 public:
  [[nodiscard]] static double difftime(time_t later, time_t earlier) {
    return static_cast<double>(later) - static_cast<double>(earlier);
  }

  [[nodiscard]] static time_t mktime(struct tm* value) {
    if (value == nullptr) {
      errno = EINVAL;
      return static_cast<time_t>(-1);
    }
    int64_t year = static_cast<int64_t>(value->tm_year) + 1900;
    int64_t month = value->tm_mon;
    year += month / 12;
    month %= 12;
    if (month < 0) {
      month += 12;
      year--;
    }
    int64_t seconds =
        CivilCalendar::days_from_civil(year, static_cast<unsigned>(month) + 1,
                                       1) *
            86400 +
        static_cast<int64_t>(value->tm_mday - 1) * 86400 +
        static_cast<int64_t>(value->tm_hour) * 3600 +
        static_cast<int64_t>(value->tm_min) * 60 + value->tm_sec;
    time_t result = static_cast<time_t>(seconds);
    if (static_cast<int64_t>(result) != seconds) {
      errno = EOVERFLOW;
      return static_cast<time_t>(-1);
    }
    struct tm normalized{};
#if defined(__DAVECC_HAS_HOST_TZDB__)
    if (TimeZone::localtime_r(&result, &normalized) != nullptr) {
      seconds -= normalized.tm_gmtoff;
      result = static_cast<time_t>(seconds);
      if (static_cast<int64_t>(result) != seconds) {
        errno = EOVERFLOW;
        return static_cast<time_t>(-1);
      }
    }
#endif
    if (TimeZone::localtime_r(&result, &normalized) == nullptr) {
      return static_cast<time_t>(-1);
    }
    *value = normalized;
    return result;
  }
};

struct tm g_broken_down;
char g_formatted[26];

}  // namespace davecc::libc::time

extern "C" {

int timespec_get(struct timespec* result, int base) {
  return davecc::libc::time::PosixClock::timespec_get(result, base);
}

int timespec_getres(struct timespec* result, int base) {
  return davecc::libc::time::PosixClock::timespec_getres(result, base);
}

#if !defined(__DAVECC_NATIVE_DARWIN__)
int clock_gettime(clockid_t clock_id, struct timespec* result) {
  return davecc::libc::time::PosixClock::gettime(clock_id, result);
}

int clock_settime(clockid_t clock_id, const struct timespec* tp) {
  return davecc::libc::time::PosixClock::settime(clock_id, tp);
}

int clock_getres(clockid_t clock_id, struct timespec* result) {
  return davecc::libc::time::PosixClock::getres(clock_id, result);
}

int nanosleep(const struct timespec* requested, struct timespec* remaining) {
  return davecc::libc::time::PosixClock::nanosleep(requested, remaining);
}

int clock_nanosleep(clockid_t clock_id, int flags,
                    const struct timespec* requested,
                    struct timespec* remaining) {
  if (requested == nullptr || requested->tv_sec < 0 ||
      requested->tv_nsec < 0 || requested->tv_nsec >= 1000000000L ||
      (flags != 0 && flags != TIMER_ABSTIME) ||
      (clock_id != CLOCK_REALTIME && clock_id != CLOCK_MONOTONIC)) {
    return EINVAL;
  }
#if defined(SYS_clock_nanosleep)
#if defined(__DAVECC_DAVEOS__)
  pthread_testcancel();
#endif
  const long syscall_result =
      syscall(SYS_clock_nanosleep, clock_id, flags, requested,
              (flags & TIMER_ABSTIME) != 0 ? nullptr : remaining);
#if defined(__DAVECC_DAVEOS__)
  pthread_testcancel();
#endif
  if (syscall_result < 0) {
    return static_cast<int>(-syscall_result);
  }
  return 0;
#else
  (void)remaining;
  return ENOSYS;
#endif
}

int usleep(useconds_t microseconds) {
  return davecc::libc::time::PosixClock::usleep(microseconds);
}
#endif

struct tm* gmtime_r(const time_t* time_point, struct tm* result) {
  return davecc::libc::time::TimeZone::gmtime_r(time_point, result);
}

struct tm* localtime_r(const time_t* time_point, struct tm* result) {
  return davecc::libc::time::TimeZone::localtime_r(time_point, result);
}

struct tm* gmtime(const time_t* time_point) {
  return gmtime_r(time_point, &davecc::libc::time::g_broken_down);
}

struct tm* localtime(const time_t* time_point) {
  return localtime_r(time_point, &davecc::libc::time::g_broken_down);
}

char* asctime_r(const struct tm* value, char* buffer) {
  return davecc::libc::time::CivilFormat::asctime_r(value, buffer);
}

char* asctime(const struct tm* value) {
  return asctime_r(value, davecc::libc::time::g_formatted);
}

char* ctime_r(const time_t* time_point, char* buffer) {
  struct tm value;
  if (time_point == nullptr || localtime_r(time_point, &value) == nullptr) {
    return nullptr;
  }
  return asctime_r(&value, buffer);
}

char* ctime(const time_t* time_point) {
  return ctime_r(time_point, davecc::libc::time::g_formatted);
}

double difftime(time_t later, time_t earlier) {
  return davecc::libc::time::CivilConvert::difftime(later, earlier);
}

time_t mktime(struct tm* value) {
  return davecc::libc::time::CivilConvert::mktime(value);
}

time_t timegm(struct tm* value) {
  if (value == nullptr) {
    return static_cast<time_t>(-1);
  }
  int year = value->tm_year + 1900;
  int month = value->tm_mon;
  int day = value->tm_mday;
  while (month < 0) {
    month += 12;
    year--;
  }
  while (month > 11) {
    month -= 12;
    year++;
  }
  static const int kDaysBeforeMonth[12] = {0,   31,  59,  90,  120, 151,
                                           181, 212, 243, 273, 304, 334};
  auto is_leap = [](int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
  };
  long days = 0;
  if (year >= 1970) {
    for (int y = 1970; y < year; y++) {
      days += is_leap(y) ? 366 : 365;
    }
  } else {
    for (int y = year; y < 1970; y++) {
      days -= is_leap(y) ? 366 : 365;
    }
  }
  days += kDaysBeforeMonth[month];
  if (month > 1 && is_leap(year)) {
    days++;
  }
  days += day - 1;
  time_t t = static_cast<time_t>(days) * 86400 + value->tm_hour * 3600 +
             value->tm_min * 60 + value->tm_sec;
  struct tm normalized;
  if (gmtime_r(&t, &normalized) != nullptr) {
    *value = normalized;
  }
  return t;
}

size_t strftime(char* output, size_t capacity, const char* format,
                const struct tm* value) {
  return davecc::libc::time::CivilFormat::strftime(output, capacity, format,
                                                   value);
}

char* strptime(const char* input, const char* format, struct tm* value) {
  return davecc::libc::time::CivilFormat::strptime(input, format, value);
}

char* tzname[] = {"UTC", "UTC"};
long timezone = 0;
int daylight = 0;

void tzset(void) {}

}  // extern "C"
