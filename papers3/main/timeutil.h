// Calendrier et heure d'ete europeenne, sans dependance (testable sur PC)
#pragma once
#include <stdint.h>

// Jours depuis le 01/01/1970 (calendrier gregorien)
inline int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  int64_t yoe = y - era * 400;
  int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

inline void civilFromDays(int64_t z, int& y, int& m, int& d) {
  z += 719468;
  int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  int64_t doe = z - era * 146097;
  int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  int64_t mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y = (int)(yoe + era * 400 + (m <= 2));
}

inline int daysInMonth(int y, int m) {
  return (int)(daysFromCivil(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - daysFromCivil(y, m, 1));
}

// Dernier dimanche du mois, 01:00 UTC
inline int64_t lastSundayUtc(int y, int m) {
  int64_t last = daysFromCivil(y, m, daysInMonth(y, m));
  int wd = (int)((last + 4) % 7);  // 0 = dimanche (01/01/1970 : jeudi)
  return (last - wd) * 86400 + 3600;
}

inline bool euSummer(int64_t utc) {
  int y, m, d;
  civilFromDays(utc / 86400, y, m, d);
  return utc >= lastSundayUtc(y, 3) && utc < lastSundayUtc(y, 10);
}

