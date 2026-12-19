"""Test VisionCare dau-cuoi: loa laptop dong vai NGUOI HOI.

Moi lan kinh bao bam nut (that: "BAM NUT", gia lap: "GIA LAP BAM NUT"), script
phat mot cau hoi tieng Viet (TTS "Microsoft An" cua Windows) ra loa laptop de
mic PDM tren board thu. Dong thoi ghi lai log Serial va tong ket tung luot:
server nghe gi, reply co bao nhieu byte tieng 0x02, kinh da phat chua.

    python tools/demo_e2e.py                    # COM8, cho ban bam nut that
    python tools/demo_e2e.py --auto 3           # 3 luot gia lap (lenh 'P', giu 6 s)
    python tools/demo_e2e.py -t 300 --send c    # chup thu camera luc dau, chay 300 s

Dat laptop sat board (mic o mat duoi expansion Sense), am luong vua phai.
Dong Serial Monitor cua IDE truoc khi chay.
"""
import argparse
import datetime as dt
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import winsound

import serial

QUESTIONS = ["Trước mặt tôi có gì?", "Đọc chữ trước mặt giúp tôi.", "Bây giờ là mấy giờ?"]


def make_wavs(texts):
    d = tempfile.mkdtemp(prefix="vc_q_")
    paths = [os.path.join(d, f"q{i}.wav") for i in range(len(texts))]
    lines = ["Add-Type -AssemblyName System.Speech",
             "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer",
             "try { $s.SelectVoice('Microsoft An') } catch { Write-Host 'khong co giong Microsoft An' }"]
    for t, p in zip(texts, paths):
        t = t.replace("'", "''")
        lines += [f"$s.SetOutputToWaveFile('{p}')", f"$s.Speak('{t}')"]
    lines.append("$s.SetOutputToNull()")
    script = os.path.join(d, "tts.ps1")
    with open(script, "w", encoding="utf-8-sig") as f:
        f.write("\n".join(lines))
    # pwsh (7) thay duoc giong OneCore "Microsoft An"; Windows PowerShell 5.1 thi
    # khong — chi doc giong tieng Anh.
    exe = "pwsh" if shutil.which("pwsh") else "powershell"
    subprocess.run([exe, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script], check=True)
    return paths


def open_port(port):
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = port, 115200, 0.05
    ser.dtr = False  # khong dong chan reset cua USB-Serial/JTAG
    ser.rts = False
    while True:
        try:
            ser.open()
            return ser
        except serial.SerialException:
            print(f"[pc] chua thay {port} — cam board vao...", flush=True)
            time.sleep(2.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-p", "--port", default="COM8")
    ap.add_argument("-t", "--seconds", type=float, default=0, help="0 = toi khi Ctrl+C")
    ap.add_argument("--auto", type=int, default=0, help="so luot gia lap (lenh 'P')")
    ap.add_argument("--send", action="append", default=[], help="lenh Serial go luc dau")
    ap.add_argument("--out", default=None, help="file log")
    ap.add_argument("--start", type=int, default=0, help="bat dau tu cau hoi so may (0..2)")
    ap.add_argument("--status-every", type=float, default=0, help="go 'v' moi N giay (xem live)")
    a = ap.parse_args()

    wavs = make_wavs(QUESTIONS)
    logname = a.out or f"demo_e2e_{dt.datetime.now():%Y%m%d_%H%M%S}.log"
    log = open(logname, "w", encoding="utf-8")
    ser = open_port(a.port)
    # Board co the da khoi dong xong truoc khi mo cong: hoi trang thai phien de
    # khong ngoi cho dong "SAN SANG" da troi qua.
    ser.write(b"v")
    print(f"[pc] mo {a.port}. Giu nut BOOT -> laptop doc cau hoi -> nha nut. Ctrl+C de dung.")

    t0 = time.time()
    turns = []          # moi luot: dict
    nonaudio = []       # tin server KHONG phai tieng: (ts, dong log)
    camlog = []         # dong log ve camera
    NONAUDIO_RE = re.compile(r"^<< (cue|cam|capture|end|HAZARD|CUOC GOI)|Server bao loi|Khung text la|"
                             r"audio=khong|reply_end .*: 0 byte")
    CAM_RE = re.compile(r"CAMERA HONG|Camera:|frame|THU CHUP|khung \d|chup duoc|Anh luot san sang|"
                        r"Day xong anh|Khong co anh|Do sang|do net|Do net", re.I)
    qi = a.start
    next_status = time.time() + (a.status_every or 1e9)
    auto_left = a.auto
    next_auto = 0.0
    ready = False
    sent_init = False
    pending = b""
    last_rx = time.time()
    poked = False

    def cur():
        return turns[-1] if turns else None

    try:
        while not a.seconds or time.time() - t0 < a.seconds:
            now = time.time()
            if ready and not sent_init:
                for c in a.send:
                    ser.write(c.encode())
                    time.sleep(0.3)
                sent_init = True
                next_auto = now + 2
            if a.status_every and now >= next_status:
                ser.write(b"v")
                next_status = now + a.status_every
            if ready and auto_left and now >= next_auto:
                t = cur()
                if not t or t.get("done") or now - t["t"] > 25:
                    ser.write(b"P")
                    auto_left -= 1
                    next_auto = now + 8
            # Du luot va luot cuoi xong: cho them 20 s de bat tin server tu day
            # (result-* cua OCR/live, hazard) roi moi dung.
            if (a.auto and not auto_left and len(turns) >= a.auto and cur().get("done")
                    and time.time() - cur().get("done_at", now) > 20):
                break

            try:
                data = ser.read(4096)
            except serial.SerialException:
                print("[pc] mat cong — cho board noi lai...", flush=True)
                ser.close()
                ser = open_port(a.port)
                ser.write(b"v")
                last_rx = time.time()
                continue
            if not data:
                # Rut cap roi cam lai: Windows doi khi giu handle cu ma khong bao
                # loi, doc mai ra rong. Im 15 s -> hoi 'v'; them 5 s -> mo lai cong.
                idle = time.time() - last_rx
                if idle > 20:
                    print("[pc] cong im 20 s — mo lai", flush=True)
                    ser.close()
                    ser = open_port(a.port)
                    ser.write(b"v")
                    last_rx = time.time()
                elif idle > 15 and not poked:
                    ser.write(b"v")
                    poked = True
                continue
            last_rx = time.time()
            poked = False
            pending += data
            *lines, pending = pending.split(b"\n")
            for raw in lines:
                text = raw.decode("utf-8", "replace").rstrip("\r")
                if not text.strip():
                    continue
                ts = time.time() - t0
                log.write(f"{ts:7.2f} {text}\n")
                log.flush()
                mark = ""
                if NONAUDIO_RE.search(text):
                    nonaudio.append((ts, text.strip()))
                if CAM_RE.search(text) and "[pc]" not in text:
                    camlog.append((ts, text.strip()))
                if "SAN SANG" in text and "Phien" in text:   # ca dong 'v' "Phien   : SAN SANG"
                    ready = True
                if "BAM NUT =====" in text and "NGHE MAY" not in text and "CUP MAY" not in text:
                    wav = wavs[qi % len(wavs)]
                    turns.append({"t": time.time(), "q": QUESTIONS[qi % len(QUESTIONS)],
                                  "sim": "GIA LAP" in text})
                    qi += 1
                    winsound.PlaySound(wav, winsound.SND_FILENAME | winsound.SND_ASYNC)
                    mark = f"   [pc] loa laptop doc: \"{turns[-1]['q']}\""
                t = cur()
                if t and not t.get("done"):
                    m = re.search(r'server nghe: "(.*)" -> (\S+)', text)
                    if m:
                        t["stt"], t["intent"] = m.group(1), m.group(2)
                    if text.startswith("<< reply ") and "cua luot cu" not in text and not t.get("reply"):
                        t["reply"] = text
                        m = re.search(r"(\d+) ms sau nha", text)
                        t["lat"] = m.group(1) if m else "?"
                    m = re.search(r"reply_end .*?: (\d+) byte", text)
                    if m and t.get("reply"):
                        t["bytes"] = int(m.group(1))
                    if text.startswith(">> played") and t.get("reply"):
                        t["played"] = "aborted" not in text
                        t["done"] = True
                        t["done_at"] = time.time()
                    if "keu loi" in text or "Mat phien" in text or "Khong co anh" in text:
                        t.setdefault("notes", []).append(text.strip())
                        # "Duong len ket qua ... keu loi" chi la canh bao: reply van co the toi sau.
                        if ("keu loi" in text and "Duong len" not in text) or "Mat phien" in text:
                            t["done"] = True
                            t["done_at"] = time.time()
                    if "dung vi" in text or re.match(r"Thu \d+ ms", text):
                        t.setdefault("rec", []).append(text.strip())
                    if "Anh luot san sang" in text:
                        t["photo"] = True
                print(f"{ts:7.2f} {text}{mark}", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        ser.close()
        log.close()
        print("\n===== TONG KET =====")
        if not turns:
            print("Khong co luot nao (chua bam nut / chua co phien).")
        for i, t in enumerate(turns, 1):
            kind = "gia lap" if t["sim"] else "BAM THAT"
            print(f"Luot {i} ({kind}) hoi: \"{t['q']}\"")
            print(f"   anh        : {'co' if t.get('photo') else 'KHONG'}")
            print(f"   thu am     : {' | '.join(t.get('rec', [])) or '-'}")
            print(f"   server nghe: {t.get('stt', '-')!r} -> {t.get('intent', '-')}")
            print(f"   reply      : {'co, ' + t['lat'] + ' ms sau nha' if t.get('reply') else 'KHONG'}")
            b = t.get("bytes")
            print(f"   tieng 0x02 : {str(b) + ' B (~' + str(b // 8) + ' ms)' if b is not None else 'khong co reply_end'}")
            print(f"   da phat    : {t.get('played', False)}")
            for n in t.get("notes", []):
                print(f"   !! {n}")
        print("\n--- Server tra KHAC am thanh ---")
        if not nonaudio:
            print("(khong co)")
        for ts, s in nonaudio:
            print(f"{ts:7.2f} {s}")
        print("\n--- Camera ---")
        if not camlog:
            print("(khong co dong log nao ve camera)")
        for ts, s in camlog[-15:]:
            print(f"{ts:7.2f} {s}")
        print(f"\nLog: {os.path.abspath(logname)}")


if __name__ == "__main__":
    sys.exit(main())
