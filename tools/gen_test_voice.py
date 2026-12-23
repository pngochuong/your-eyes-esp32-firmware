#!/usr/bin/env python3
"""Sinh src/diag/test_voice_data.h: cac cau lenh giong noi mau nhung vao flash.

Dung de chay end-to-end tren board KHONG can noi/bam nut: lenh Serial `k<n>`
gui cau thu n nhu mot luot bam nut that (anh that tu camera + tieng tu flash),
`K` chay het kich ban. Xem src/diag/test_voice.h.

Nguon: wav 16 kHz cua ban do STT (stt-bench-cache/cmd, giong TTS sach). Moi cau
duoc dem 0.4 s im lang hai dau (VAD cua server can khoang lang) roi nen IMA
ADPCM khoi 256 bang ffmpeg — DUNG dinh dang ma kinh gui len (0x03).

    python3 tools/gen_test_voice.py [--src ../../stt-bench-cache]
"""
from __future__ import annotations

import argparse
import subprocess
import struct
import unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# (lan/intent, cau, file wav trong stt-bench-cache). Khong co lenh goi/nhan/
# khan cap: chay thu tren server that se toi nguoi that.
SCRIPT = [
    ("chat",      "Ai sáng tác bài nối vòng tay lớn", "cmd/c575b7fe_v0_clean.wav"),
    ("space",     "Mô tả không gian xung quanh",      "cmd/06e5b050_v0_clean.wav"),
    ("hazard",    "Kiểm tra chướng ngại vật",         "cmd/60f4e187_v0_clean.wav"),
    ("find",      "Chai nước suối để ở đâu",          "cmd/6279348a_v0_clean.wav"),
    ("money",     "Tờ này mệnh giá bao nhiêu",        "cmd/c1796c5f_v0_clean.wav"),
    ("ocr",       "Chữ này nghĩa là gì",              "cmd/6d1147b0_v0_clean.wav"),
    ("alert_on",  "Bật cảnh báo vật cản",             "cmd/5348806a_v0_clean.wav"),
    ("alert_off", "Dừng cảnh báo",                    "cmd/252846c9_v0_clean.wav"),
]
PAD_S = 0.4


def ascii_vi(s: str) -> str:
    s = s.replace("đ", "d").replace("Đ", "D")
    return unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode()


_STEP = [
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767]
_IDX = [-1, -1, -1, -1, 2, 4, 6, 8]
BLOCK, PER_BLOCK = 256, 505


def _encode_block(pcm: list[int], idx: int) -> tuple[bytes, int]:
    """Mot khoi IMA/DVI chuan (fmt 0x0011): 4 byte dau = mau dau + chi so buoc."""
    pred = pcm[0]
    out = bytearray(struct.pack("<hBB", pred, idx, 0))
    nib = []
    for x in pcm[1:]:
        step = _STEP[idx]
        diff = x - pred
        code = 0
        if diff < 0:
            code, diff = 8, -diff
        delta = step >> 3
        if diff >= step:
            code |= 4; diff -= step; delta += step
        step >>= 1
        if diff >= step:
            code |= 2; diff -= step; delta += step
        step >>= 1
        if diff >= step:
            code |= 1; delta += step
        pred = pred - delta if code & 8 else pred + delta
        pred = max(-32768, min(32767, pred))
        idx = max(0, min(88, idx + _IDX[code & 7]))
        nib.append(code)
    for i in range(0, len(nib), 2):
        out.append(nib[i] | (nib[i + 1] << 4))
    return bytes(out), idx


def adpcm_raw(wav: Path) -> tuple[bytes, int]:
    pad = f"adelay={int(PAD_S * 1000)},apad=pad_dur={PAD_S}"
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", str(wav), "-af", pad, "-ar", "16000",
         "-ac", "1", "-f", "s16le", "-"],
        check=True, capture_output=True).stdout
    pcm = list(struct.unpack(f"<{len(raw) // 2}h", raw))
    pcm += [0] * (-len(pcm) % PER_BLOCK)
    data, idx = bytearray(), 0
    for i in range(0, len(pcm), PER_BLOCK):
        b, idx = _encode_block(pcm[i:i + PER_BLOCK], idx)
        data += b
    return bytes(data), len(pcm)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=str(ROOT.parent.parent / "stt-bench-cache"))
    a = ap.parse_args()
    src = Path(a.src)

    lines = [
        "// SINH TU DONG boi tools/gen_test_voice.py — dung sua tay.",
        "// Cau lenh mau IMA ADPCM 16 kHz mono khoi 256 (dinh dang 0x03).",
        "#pragma once",
        "#include <stdint.h>",
        "#include <stddef.h>",
        "",
    ]
    table = []
    total = 0
    for n, (label, text, rel) in enumerate(SCRIPT):
        data, samples = adpcm_raw(src / rel)
        total += len(data)
        lines.append(f"// {n}: [{label}] {ascii_vi(text)}")
        lines.append(f"static const uint8_t TV_{n}[{len(data)}] = {{")
        for i in range(0, len(data), 24):
            lines.append("  " + ",".join(f"0x{b:02x}" for b in data[i:i + 24]) + ",")
        lines.append("};")
        table.append(f'  {{ "{label}", "{ascii_vi(text)}", TV_{n}, sizeof(TV_{n}) }},')
    lines += [
        "",
        "struct TestVoice { const char *label; const char *text; const uint8_t *adpcm; size_t bytes; };",
        "static const TestVoice TEST_VOICES[] = {",
        *table,
        "};",
        "static const int TEST_VOICE_COUNT = sizeof(TEST_VOICES) / sizeof(TEST_VOICES[0]);",
        "",
    ]
    out = ROOT / "src" / "diag" / "test_voice_data.h"
    out.write_text("\n".join(lines))
    print(f"{out}: {len(SCRIPT)} cau, {total} byte ADPCM")


if __name__ == "__main__":
    main()
