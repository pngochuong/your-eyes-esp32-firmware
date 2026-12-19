// Ep -O2 cho rieng file nay: core build -Os, ma day la vong lap nong nhat cua
// live (moi khung ~2800 khoi 8x8).
#pragma GCC optimize("O2")

#include "jpeg_yuv.h"

#include <string.h>

namespace {

// Vi tri zigzag k -> chi so tu nhien (hang * 8 + cot).
constexpr uint8_t ZZ[64] = {
   0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
  35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
  58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// Bang luong tu chuan (phu luc K.1), thu tu tu nhien.
constexpr uint8_t Q_LUMA[64] = {
  16, 11, 10, 16, 24, 40, 51, 61,   12, 12, 14, 19, 26, 58, 60, 55,
  14, 13, 16, 24, 40, 57, 69, 56,   14, 17, 22, 29, 51, 87, 80, 62,
  18, 22, 37, 56, 68,109,103, 77,   24, 35, 55, 64, 81,104,113, 92,
  49, 64, 78, 87,103,121,120,101,   72, 92, 95, 98,112,100,103, 99,
};
constexpr uint8_t Q_CHROMA[64] = {
  17, 18, 24, 47, 99, 99, 99, 99,   18, 21, 26, 66, 99, 99, 99, 99,
  24, 26, 56, 99, 99, 99, 99, 99,   47, 66, 99, 99, 99, 99, 99, 99,
  99, 99, 99, 99, 99, 99, 99, 99,   99, 99, 99, 99, 99, 99, 99, 99,
  99, 99, 99, 99, 99, 99, 99, 99,   99, 99, 99, 99, 99, 99, 99, 99,
};

// Bang Huffman chuan (phu luc K.3). Khong duoc sua mot so: header DHT ghi
// dung cac mang nay, lech mot o la bo giai ma doc ra rac.
constexpr uint8_t DC_Y_BITS[16] = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0 };
constexpr uint8_t DC_C_BITS[16] = { 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0 };
constexpr uint8_t DC_VALS[12]   = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };

constexpr uint8_t AC_Y_BITS[16] = { 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d };
constexpr uint8_t AC_Y_VALS[162] = {
  0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
  0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
  0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
  0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
  0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
  0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
  0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
  0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
  0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
  0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
  0xf9,0xfa,
};
constexpr uint8_t AC_C_BITS[16] = { 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77 };
constexpr uint8_t AC_C_VALS[162] = {
  0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
  0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
  0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
  0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
  0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
  0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
  0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
  0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
  0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
  0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
  0xf9,0xfa,
};

// Ma Huffman theo ky hieu, dung LUC BIEN DICH tu cac bang tren — nam trong
// flash, khong ton RAM, khong co buoc khoi tao nao de quen hay de dua nhau.
struct Huff {
  uint16_t code[256];
  uint8_t  size[256];
};

constexpr Huff buildHuff(const uint8_t *bits, const uint8_t *vals) {
  Huff h{};
  int code = 0, k = 0;
  for (int len = 1; len <= 16; len++) {
    for (int i = 0; i < bits[len - 1]; i++) {
      h.code[vals[k]] = (uint16_t)code;
      h.size[vals[k]] = (uint8_t)len;
      code++;
      k++;
    }
    code <<= 1;
  }
  return h;
}

constexpr Huff HUF_DC_Y = buildHuff(DC_Y_BITS, DC_VALS);
constexpr Huff HUF_DC_C = buildHuff(DC_C_BITS, DC_VALS);
constexpr Huff HUF_AC_Y = buildHuff(AC_Y_BITS, AC_Y_VALS);
constexpr Huff HUF_AC_C = buildHuff(AC_C_BITS, AC_C_VALS);

// He so AAN: DCT float ra he so da nhan san cac thua so nay, bu vao bang chia.
constexpr float AAN[8] = { 1.0f, 1.387039845f, 1.306562965f, 1.175875602f,
                           1.0f, 0.785694958f, 0.541196100f, 0.275899379f };

// ---------------------------------------------------------------- ghi bit
struct Bits {
  uint8_t *p;
  uint8_t *end;
  uint32_t acc;
  int      n;
  bool     over;

  inline void byte(uint8_t b) {
    if (p < end) *p++ = b;
    else         over = true;
  }
  // len <= 16. Byte 0xFF trong du lieu entropy phai chen 0x00 sau no.
  inline void put(uint32_t code, int len) {
    acc = (acc << len) | (code & ((1u << len) - 1));
    n += len;
    while (n >= 8) {
      n -= 8;
      uint8_t b = (uint8_t)(acc >> n);
      byte(b);
      if (b == 0xFF) byte(0);
    }
  }
  void flush() {
    if (n > 0) put(0x7F, 8 - n);   // dem bang bit 1, dung chuan
  }
  void word(uint16_t v) { byte(v >> 8); byte(v & 0xFF); }
};

// ------------------------------------------------------- DCT float AAN (IJG)
static inline void fdct1(float *d, int s) {
  float t0 = d[0] + d[7 * s], t7 = d[0] - d[7 * s];
  float t1 = d[s] + d[6 * s], t6 = d[s] - d[6 * s];
  float t2 = d[2 * s] + d[5 * s], t5 = d[2 * s] - d[5 * s];
  float t3 = d[3 * s] + d[4 * s], t4 = d[3 * s] - d[4 * s];

  float t10 = t0 + t3, t13 = t0 - t3;
  float t11 = t1 + t2, t12 = t1 - t2;
  d[0]     = t10 + t11;
  d[4 * s] = t10 - t11;
  float z1 = (t12 + t13) * 0.707106781f;
  d[2 * s] = t13 + z1;
  d[6 * s] = t13 - z1;

  t10 = t4 + t5;
  t11 = t5 + t6;
  t12 = t6 + t7;
  float z5 = (t10 - t12) * 0.382683433f;
  float z2 = 0.541196100f * t10 + z5;
  float z4 = 1.306562965f * t12 + z5;
  float z3 = t11 * 0.707106781f;
  float z11 = t7 + z3, z13 = t7 - z3;
  d[5 * s] = z13 + z2;
  d[3 * s] = z13 - z2;
  d[s]     = z11 + z4;
  d[7 * s] = z11 - z4;
}

static inline int nbits(int v) {
  if (v < 0) v = -v;
  return v ? 32 - __builtin_clz((unsigned)v) : 0;
}

// Nen mot khoi da tru 128. fqz: bang chia theo thu tu ZIGZAG. Tra DC moi.
static int encodeBlock(Bits &bw, float *b, const float *fqz, int dcPrev,
                       const Huff &hdc, const Huff &hac) {
  for (int r = 0; r < 8; r++) fdct1(b + r * 8, 1);
  for (int c = 0; c < 8; c++) fdct1(b + c, 8);

  int q[64];
  int last = 0;
  for (int k = 0; k < 64; k++) {
    float v = b[ZZ[k]] * fqz[k];
    int   iv = (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
    q[k] = iv;
    if (iv) last = k;
  }

  int diff = q[0] - dcPrev;
  int s = nbits(diff);
  bw.put(hdc.code[s], hdc.size[s]);
  if (s) bw.put((uint32_t)(diff < 0 ? diff - 1 : diff), s);

  int run = 0;
  for (int k = 1; k <= last; k++) {
    int v = q[k];
    if (!v) { run++; continue; }
    while (run >= 16) {                       // ZRL: 16 so 0 lien
      bw.put(hac.code[0xF0], hac.size[0xF0]);
      run -= 16;
    }
    s = nbits(v);
    int sym = (run << 4) | s;
    bw.put(hac.code[sym], hac.size[sym]);
    bw.put((uint32_t)(v < 0 ? v - 1 : v), s);
    run = 0;
  }
  if (last < 63) bw.put(hac.code[0x00], hac.size[0x00]);   // EOB
  return q[0];
}

// ----------------------------------------------------------- doc anh vao
struct Src {
  const uint8_t *buf;
  int stride;     // byte moi hang anh VAO
  int scale;
  int ow, oh;     // kich thuoc anh RA
};

// Lay mot MCU 16x16 (anh RA) ve Y[256] (hang 16) + Cb/Cr 8x8, da tru 128.
// Ngoai mep thi lap lai diem cuoi (kep toa do).
static void fetchMcu(const Src &s, int mx, int my, float *Y, float *Cb, float *Cr,
                     uint32_t &ySum) {
  int acU[64], acV[64];
  memset(acU, 0, sizeof(acU));
  memset(acV, 0, sizeof(acV));
  int gx[16];
  for (int xx = 0; xx < 16; xx++) {
    int ox = mx * 16 + xx;
    gx[xx] = ox < s.ow ? ox : s.ow - 1;
  }
  uint32_t sum = 0;

  for (int yy = 0; yy < 16; yy++) {
    int oy = my * 16 + yy;
    if (oy >= s.oh) oy = s.oh - 1;
    float *yrow = Y + yy * 16;
    int *u = acU + (yy >> 1) * 8;
    int *v = acV + (yy >> 1) * 8;

    if (s.scale == 1) {
      const uint8_t *r = s.buf + (size_t)oy * s.stride;
      for (int xx = 0; xx < 16; xx++) {
        int ox = gx[xx];
        const uint8_t *g = r + (ox >> 1) * 4;        // nhom Y0 U Y1 V
        int yv = g[(ox & 1) * 2];
        yrow[xx] = (float)(yv - 128);
        sum += yv;
        u[xx >> 1] += g[1];
        v[xx >> 1] += g[3];
      }
    } else {
      // Diem RA ox = nhom ox cua hai hang 2*oy, 2*oy+1: doc nguyen tu 32 bit.
      const uint32_t *r0 = (const uint32_t *)(s.buf + (size_t)(2 * oy) * s.stride);
      const uint32_t *r1 = (const uint32_t *)((const uint8_t *)r0 + s.stride);
      for (int xx = 0; xx < 16; xx++) {
        uint32_t w0 = r0[gx[xx]], w1 = r1[gx[xx]];
        int yv = (int)(((w0 & 0xFF) + ((w0 >> 16) & 0xFF) + (w1 & 0xFF) +
                        ((w1 >> 16) & 0xFF) + 2) >> 2);
        yrow[xx] = (float)(yv - 128);
        sum += yv;
        u[xx >> 1] += (int)(((w0 >> 8) & 0xFF) + ((w1 >> 8) & 0xFF));
        v[xx >> 1] += (int)((w0 >> 24) + (w1 >> 24));
      }
    }
  }

  // scale 1: moi mau mau gom 2 cot x 2 hang = 4 lan cong; scale 2: gap doi.
  const float k = s.scale == 1 ? 0.25f : 0.125f;
  for (int i = 0; i < 64; i++) {
    Cb[i] = (float)acU[i] * k - 128.0f;
    Cr[i] = (float)acV[i] * k - 128.0f;
  }
  ySum += sum;
}

static void quantTable(const uint8_t *base, int quality, uint8_t *qt) {
  int sc = quality < 50 ? 5000 / quality : 200 - quality * 2;
  for (int i = 0; i < 64; i++) {
    int t = (base[i] * sc + 50) / 100;
    qt[i] = (uint8_t)(t < 1 ? 1 : t > 255 ? 255 : t);
  }
}

static void writeDht(Bits &bw, uint8_t cls, const uint8_t *bits, const uint8_t *vals, int nv) {
  bw.byte(cls);
  for (int i = 0; i < 16; i++) bw.byte(bits[i]);
  for (int i = 0; i < nv; i++) bw.byte(vals[i]);
}

}  // namespace

size_t jpegFromYuyv(const uint8_t *yuyv, int w, int h, int scale, int quality,
                    uint8_t *out, size_t cap, uint8_t *meanY) {
  if (!yuyv || !out || w < 16 || h < 16 || (w & 1)) return 0;
  if (scale != 1 && scale != 2) return 0;
  if (((uintptr_t)yuyv & 3) || ((w * 2) & 3)) return 0;   // doc 32 bit
  if (quality < 1)   quality = 1;
  if (quality > 100) quality = 100;

  Src s;
  s.buf = yuyv;
  s.stride = w * 2;
  s.scale = scale;
  s.ow = w / scale;
  s.oh = h / scale;
  if (s.ow & 1) s.ow--;

  uint8_t qtY[64], qtC[64];
  quantTable(Q_LUMA, quality, qtY);
  quantTable(Q_CHROMA, quality, qtC);
  float fqY[64], fqC[64];                        // thu tu zigzag
  for (int k = 0; k < 64; k++) {
    int i = ZZ[k];
    float a = AAN[i >> 3] * AAN[i & 7] * 8.0f;
    fqY[k] = 1.0f / ((float)qtY[i] * a);
    fqC[k] = 1.0f / ((float)qtC[i] * a);
  }

  Bits bw{out, out + cap, 0, 0, false};

  // SOI + APP0 JFIF
  bw.word(0xFFD8);
  bw.word(0xFFE0); bw.word(16);
  bw.byte('J'); bw.byte('F'); bw.byte('I'); bw.byte('F'); bw.byte(0);
  bw.word(0x0101); bw.byte(0); bw.word(1); bw.word(1); bw.byte(0); bw.byte(0);

  // DQT: hai bang, thu tu zigzag
  bw.word(0xFFDB); bw.word(2 + 2 * 65);
  bw.byte(0x00); for (int k = 0; k < 64; k++) bw.byte(qtY[ZZ[k]]);
  bw.byte(0x01); for (int k = 0; k < 64; k++) bw.byte(qtC[ZZ[k]]);

  // SOF0: 8 bit, 3 thanh phan, Y 2x2 (4:2:0)
  bw.word(0xFFC0); bw.word(17); bw.byte(8);
  bw.word((uint16_t)s.oh); bw.word((uint16_t)s.ow); bw.byte(3);
  bw.byte(1); bw.byte(0x22); bw.byte(0);
  bw.byte(2); bw.byte(0x11); bw.byte(1);
  bw.byte(3); bw.byte(0x11); bw.byte(1);

  // DHT: bon bang chuan
  bw.word(0xFFC4); bw.word(2 + (17 + 12) * 2 + (17 + 162) * 2);
  writeDht(bw, 0x00, DC_Y_BITS, DC_VALS, 12);
  writeDht(bw, 0x10, AC_Y_BITS, AC_Y_VALS, 162);
  writeDht(bw, 0x01, DC_C_BITS, DC_VALS, 12);
  writeDht(bw, 0x11, AC_C_BITS, AC_C_VALS, 162);

  // SOS
  bw.word(0xFFDA); bw.word(12); bw.byte(3);
  bw.byte(1); bw.byte(0x00);
  bw.byte(2); bw.byte(0x11);
  bw.byte(3); bw.byte(0x11);
  bw.byte(0); bw.byte(63); bw.byte(0);

  float Y[256], blk[64], Cb[64], Cr[64];
  int dcY = 0, dcCb = 0, dcCr = 0;
  uint32_t ySum = 0;
  const int mcuW = (s.ow + 15) / 16, mcuH = (s.oh + 15) / 16;

  for (int my = 0; my < mcuH && !bw.over; my++) {
    for (int mx = 0; mx < mcuW; mx++) {
      fetchMcu(s, mx, my, Y, Cb, Cr, ySum);
      for (int b = 0; b < 4; b++) {
        const float *src = Y + (b >> 1) * 128 + (b & 1) * 8;
        for (int r = 0; r < 8; r++) memcpy(blk + r * 8, src + r * 16, 8 * sizeof(float));
        dcY = encodeBlock(bw, blk, fqY, dcY, HUF_DC_Y, HUF_AC_Y);
      }
      dcCb = encodeBlock(bw, Cb, fqC, dcCb, HUF_DC_C, HUF_AC_C);
      dcCr = encodeBlock(bw, Cr, fqC, dcCr, HUF_DC_C, HUF_AC_C);
    }
  }

  bw.flush();
  bw.word(0xFFD9);
  if (bw.over) return 0;

  if (meanY) {
    uint32_t n = (uint32_t)mcuW * mcuH * 256;
    *meanY = (uint8_t)(ySum / n);
  }
  return (size_t)(bw.p - out);
}
