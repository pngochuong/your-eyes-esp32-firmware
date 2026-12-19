#ifndef HAZARD_CUES_H
#define HAZARD_CUES_H

// ============================================================================
// Chon clip cho mot khung `hazard` (FIRMWARE_ENDPOINTS, ban 16/12/2026)
// ============================================================================
// Lo: tu (level, dir) ra DANH SACH ma clip, dung thu tu phai phat.
//   muc 1 -> hazard_1
//   muc 2 -> hazard_1, dir_*
//   muc 3 -> hazard_1, dir_*, stop_now
// KHONG lo: phat, xep hang, tra clip trong flash, chong lam phien (server da
// loc bip lap). Thuan C — khong Arduino, khong cap phat — de kiem duoc o bat
// ky dau (lenh Serial 'h', hoac g++ tren may tinh).
//
// 🔴 Luon `hazard_1` (80 ms), KHONG ghep "hazard_<level>". hazard_2 / hazard_3
// van nam trong flash nhung la 3 nhip + am dai 600 ms: keu xong thi vat da toi.
// Muc chi doi phan LOI noi sau tieng bip.
//
// `dir` la HUONG CO VAT, khong phai lenh re. Thieu hoac la (vd "up") thi bo
// clip huong — tra "dir_up" se ra NULL va mat luon ca cau — nhung muc 3 van
// phai co `stop_now`. `kind` chi de ghi log, khong anh huong clip.
// ============================================================================
#include <string.h>

static const int HAZARD_MAX_CUES = 3;

// Tra so clip ghi vao `out` (1..3). Muc ngoai 1..3 bi kep lai.
static inline int hazardCueIds(int level, const char *dir,
                               const char *out[HAZARD_MAX_CUES]) {
  if (level < 1) level = 1;
  if (level > 3) level = 3;
  int n = 0;
  out[n++] = "hazard_1";
  if (level >= 2 && dir) {
    if      (!strcmp(dir, "left"))   out[n++] = "dir_left";
    else if (!strcmp(dir, "center")) out[n++] = "dir_center";
    else if (!strcmp(dir, "right"))  out[n++] = "dir_right";
  }
  if (level >= 3) out[n++] = "stop_now";
  return n;
}

#endif  // HAZARD_CUES_H
