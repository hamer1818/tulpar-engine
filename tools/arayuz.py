#!/usr/bin/env python3
"""Arayuz surucusu istemcisi (docs/ARAYUZ-SURUCUSU.md, docs/YAPAY-ZEKA.md): penceresiz editoru CANLI surer.

  tools/arayuz.py baslat [--size 1600x900] [--dizin D] [-- editor argumanlari...]
  tools/arayuz.py varliklar              # sahnedeki varliklar (JSON satirlari)
  tools/arayuz.py varlik_ayarla Kup "konum 1 2 3"
  tools/arayuz.py tikla "Dosya"          # her komut bir satir; yaniti basar, HATA'da cikis 1
  tools/arayuz.py ekran menu             # -> <dizin>/menu.png
  tools/arayuz.py - < komutlar.txt       # satir satir komut; ilk HATA'da durur
  tools/arayuz.py yardim                 # butun komutlar (editorun kendi tablosu)
  tools/arayuz.py gunluk                 # editorun cikti dosyasinin sonu (editor kapali olsa da)
  tools/arayuz.py bitir

Oturum: $TULPAR_ARAYUZ_DIZIN (yoksa $TMPDIR/tulpar_arayuz). Editor `--surucu-canli <dizin>/komut` ile penceresiz
kosar (pencere ACILMAZ; TULPAR_ENGINE_HEADLESS oyun icin de verilir). Komutlar o dosyanin SONUNA eklenir, yanitlar
<dizin>/yanit.txt'ye yazilir. Her komut "@kimlik" onekiyle gider ve `.son <n> tamam|HATA @kimlik` ile biter: ayni
oturuma paralel gelen istemcilerin yanitlari karismaz, bos/yorum satiri siralamayi kaydirmaz.

Oyun projesinden: `python3 tools/yapay_zeka.py <ayni komutlar>` (TULPAR_PROJE: goreli yollar ve varsayilan sahne
projeninkidir). Kutuphane olarak: `from arayuz import Oturum` (tools/mcp_sunucu.py boyle kullanir). Yalniz standart kutuphane.
"""
import glob
import itertools
import os
import re
import signal
import subprocess
import sys
import tempfile
import time

KOK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))      # kaynak agaci ya da kurulu paket
PROJE = os.path.abspath(os.environ.get("TULPAR_PROJE") or KOK)            # oyun projesi (tools/yapay_zeka.py verir)
WIN = os.name == "nt"
SATIR_MAX = 16000          # editor_surucu.cpp kSatirMax (16384) - kimlik payi
_sayac = itertools.count(1)


class SurucuHatasi(Exception):
    """Komut gonderilemedi ya da editor yanitlamadi (komutun kendi HATA'si degil)."""


def editor_yolu():
    """engine_editor: $ED, yoksa kurulu paket (<kok>/), yoksa kaynak agaci (<kok>/yapi/)."""
    ad = "engine_editor" + (".exe" if WIN else "")
    adaylar = [os.environ["ED"]] if os.environ.get("ED") else [os.path.join(KOK, ad), os.path.join(KOK, "yapi", ad)]
    try:       # AppImage: motor kopyasinda editor yok, yolu yazili (app/editor_masaustu.cpp)
        with open(os.path.join(KOK, "editor-yolu.txt"), encoding="utf-8") as f:
            adaylar.append(f.read().strip())
    except OSError:
        pass
    for a in adaylar:
        if os.path.isfile(a):
            return a
    raise SurucuHatasi(f"editor ikilisi yok: {' ya da '.join(adaylar)} (kaynak agacinda once derle: cmake -S . -B yapi && "
                       "cmake --build yapi --target engine_editor; ya da ED=<yol>)")


def proje_sahnesi():
    """Oyun projesinin ana sahnesi: oyun.tpr'nin yukledigi, yoksa assets/ altindaki ilk .sahne. Proje yoksa None."""
    if PROJE == KOK:
        return None
    try:
        with open(os.path.join(PROJE, "oyun.tpr"), encoding="utf-8") as f:
            m = re.search(r'^[^/\n]*\bsahne_yukle\("([^"]+\.sahne)b"\)', f.read(), re.M)
        if m and os.path.isfile(os.path.join(PROJE, m.group(1))):
            return os.path.join(PROJE, m.group(1))
    except OSError:
        pass
    return next(iter(sorted(glob.glob(os.path.join(glob.escape(PROJE), "assets", "*.sahne")))), None)


# --- surec kimligi -----------------------------------------------------------------------------------------
# `os.kill(pid, 0)` yetmiyordu: cokmus editor ZOMBI olarak "yasiyor" gorunuyor, pid baska surece gecebiliyor ve
# Windows'ta 0 numarali sinyal CTRL_C demek (editoru oldurur). Bu yuzden pid + baslangic ani saklanir.
def surec_damgasi(pid):
    """Yasayan surecin baslangic damgasi; yoksa/zombiyse None."""
    if WIN:
        import ctypes
        from ctypes import wintypes
        k = ctypes.WinDLL("kernel32", use_last_error=True)
        k.OpenProcess.restype = wintypes.HANDLE
        k.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        k.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
        k.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
        k.CloseHandle.argtypes = [wintypes.HANDLE]
        h = k.OpenProcess(0x1000, False, pid)   # PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            return None
        try:
            kod = wintypes.DWORD()
            t = [wintypes.FILETIME() for _ in range(4)]
            if not k.GetExitCodeProcess(h, ctypes.byref(kod)) or kod.value != 259:   # STILL_ACTIVE
                return None
            if not k.GetProcessTimes(h, *[ctypes.byref(x) for x in t]):
                return None
            return f"{t[0].dwHighDateTime}:{t[0].dwLowDateTime}"
        finally:
            k.CloseHandle(h)
    try:
        with open(f"/proc/{pid}/stat", encoding="utf-8", errors="replace") as f:
            alan = f.read().rsplit(")", 1)[1].split()
        return None if alan[0] in "ZX" else alan[19]   # 3. alan durum, 22. alan baslangic
    except (OSError, IndexError):
        if os.path.isdir("/proc/self"):
            return None
    r = subprocess.run(["ps", "-o", "stat=,lstart=", "-p", str(pid)], capture_output=True, text=True)   # macOS
    p = r.stdout.split(None, 1)
    return None if len(p) < 2 or p[0].startswith("Z") else p[1].strip()


def tirnakla(a):
    """Bir argumani surucu jetonuna cevirir (editor_surucu.cpp surucu_jetonla'nin tersi)."""
    if "\n" in a or "\r" in a:
        raise SurucuHatasi("arguman satir sonu iceremez: " + a.splitlines()[0][:60] + "...")
    if a and not any(c in a for c in ' \t"\\') and a[0] not in "@#":
        return a
    return '"' + a.replace("\\", "\\\\").replace('"', '\\"') + '"'


class Yanit:
    def __init__(self, ok, satirlar):
        self.ok = ok
        self.satirlar = satirlar

    @property
    def metin(self):
        return "\n".join(self.satirlar)

    @property
    def ozet(self):
        return self.satirlar[-1] if self.satirlar else ""


class Oturum:
    def __init__(self, dizin=None):
        self.dizin = os.path.abspath(dizin or os.environ.get("TULPAR_ARAYUZ_DIZIN") or
                                     os.path.join(os.environ.get("TMPDIR") or tempfile.gettempdir(), "tulpar_arayuz"))
        self.surec = None      # editoru bu surec actiysa Popen (zombi birakmamak icin poll edilir)

    def yol(self, *p):
        return os.path.join(self.dizin, *p)

    def gunluk(self, n=15):
        try:
            with open(self.yol("editor.log"), encoding="utf-8", errors="replace") as f:
                return "".join(f.readlines()[-n:])
        except OSError:
            return "(gunluk yok)"

    def canli(self):
        """Editor yasiyorsa pid, degilse 0."""
        if self.surec is not None and self.surec.poll() is not None:
            return 0
        try:
            with open(self.yol("pid"), encoding="utf-8") as f:
                pid, _, damga = f.read().strip().partition(" ")
            pid = int(pid)
        except (OSError, ValueError):
            return 0
        return pid if damga and surec_damgasi(pid) == damga else 0

    def _yanit_oku(self, bas=0):
        try:
            with open(self.yol("yanit.txt"), "rb") as f:
                f.seek(bas)
                return f.read()
        except OSError:
            return b""

    def baslat(self, size="1600x900", ek=(), bekle=60.0, editor=None, ortam=None):
        """Editoru acar; hazir olunca pid doner."""
        if self.canli():
            self.bitir()   # yeni oturum eskinin yerine gecer (yoksa komutlar ESKI editore giderdi)
        os.makedirs(self.dizin, exist_ok=True)
        for f in ("komut", "yanit.txt", "pid", "sayac"):
            try:
                os.remove(self.yol(f))
            except OSError:
                pass
        open(self.yol("komut"), "wb").close()
        ed = editor or editor_yolu()
        if not os.path.isfile(ed):
            raise SurucuHatasi(f"editor ikilisi yok: {ed}")
        ek = list(ek)
        if not any(a in ("--scene", "--karsilama") or a.endswith(".sahne") for a in ek) and proje_sahnesi():
            ek += ["--scene", proje_sahnesi()]
        env = dict(os.environ, **(ortam or {}))
        env["DISPLAY"] = ""
        env["WAYLAND_DISPLAY"] = ""
        env.setdefault("TULPAR_ENGINE_HEADLESS", "60")   # editorden AYRI acilan oyun (Ctrl+F5) da penceresiz
        env.setdefault("TULPAR_GOMULU_OYUNCU", "1")      # F5: oyunu BIZ oynuyoruz, otopilot degil ("0": otopilot)
        ayri = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP | 0x08000000} if WIN else {"start_new_session": True}
        with open(self.yol("editor.log"), "wb") as log:
            self.surec = subprocess.Popen(
                [ed, "--size", size, "--surucu-canli", self.yol("komut"), "--surucu-dizin", self.dizin, *ek],
                cwd=PROJE, env=env, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, **ayri)
        pid = self.surec.pid
        with open(self.yol("pid"), "w", encoding="utf-8") as f:
            f.write(f"{pid} {surec_damgasi(pid) or ''}")
        t0 = time.monotonic()
        while time.monotonic() - t0 < bekle:
            if b".hazir" in self._yanit_oku():
                return pid
            if self.surec.poll() is not None:
                raise SurucuHatasi("editor acilmadi:\n" + self.gunluk())
            time.sleep(0.05)
        self.oldur()       # yarim acilmis editor arkada kalmasin
        raise SurucuHatasi(f"editor {bekle:.0f} sn'de hazir olmadi:\n" + self.gunluk())

    def ham(self, satir, zaman_asimi=180.0):
        """Tek surucu satiri gonderir, yanitini bekler."""
        satir = satir.strip("\r\n")
        if "\n" in satir:
            raise SurucuHatasi("bir seferde tek satir gonderilir")
        if not self.canli():
            raise SurucuHatasi("editor calismiyor (once: baslat)\n" + self.gunluk())
        kimlik = f"@{os.getpid():x}.{next(_sayac):x}.{time.time_ns() & 0xffffff:x}"
        veri = f"{kimlik} {satir}\n".encode("utf-8")
        if len(veri) > SATIR_MAX:
            raise SurucuHatasi(f"komut {len(veri)} bayt, sinir {SATIR_MAX}: uzun icerik icin sahne_uygula <dosya>")
        bas = len(self._yanit_oku()) if WIN else os.path.getsize(self.yol("yanit.txt"))
        self._ekle(veri)
        t0 = time.monotonic()
        while True:
            yasiyor = self.canli()      # okumadan ONCE: kapanis yanitini (cik) kacirma
            y = self._ayikla(self._yanit_oku(bas).decode("utf-8", "replace"), kimlik)
            if y is not None:
                return y
            if not yasiyor:
                raise SurucuHatasi("editor kapandi (cokme?):\n" + self.gunluk())
            if time.monotonic() - t0 > zaman_asimi:
                raise SurucuHatasi(f"{zaman_asimi:.0f} sn'de yanit gelmedi: {satir[:80]}")
            time.sleep(0.01)

    def _ekle(self, veri):
        # Tek yazma, dosya sonuna: paralel istemcilerin satirlari birbirine girmez. Windows'ta sona ekleme atomik
        # degil, orada kisa bir kilit alinir.
        fd = os.open(self.yol("komut"), os.O_WRONLY | os.O_APPEND | getattr(os, "O_BINARY", 0))
        try:
            if WIN:
                import msvcrt
                kf = open(self.yol("kilit"), "a+b")
                try:
                    kf.seek(0)
                    msvcrt.locking(kf.fileno(), msvcrt.LK_LOCK, 1)
                    os.write(fd, veri)
                    kf.seek(0)
                    msvcrt.locking(kf.fileno(), msvcrt.LK_UNLCK, 1)
                finally:
                    kf.close()
            else:
                os.write(fd, veri)
        finally:
            os.close(fd)

    @staticmethod
    def _ayikla(metin, kimlik):
        icinde, sat = False, []
        for s in metin.split("\n")[:-1]:            # son parca yarim satir olabilir
            s = s.rstrip("\r")
            if s.startswith(".son ") and s.endswith(" " + kimlik):
                return Yanit(s.split()[2] == "tamam", sat)
            if s.startswith("> " + kimlik + " "):
                icinde = True
            elif icinde:
                sat.append(s)
        return None

    def komut(self, *jeton, zaman_asimi=180.0):
        jeton = [str(j) for j in jeton]
        if jeton[0] == "yaz" and len(jeton) == 2 and ("\n" in jeton[1]):
            # Cok satirli metin: satir + Enter. (Eskiden satir sonu bosluga donuyordu.)
            y = Yanit(True, [])
            for i, s in enumerate(jeton[1].replace("\r\n", "\n").split("\n")):
                if i:
                    y = self.ham("tus Enter", zaman_asimi)
                if y.ok and s:
                    y = self.ham("yaz " + '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"', zaman_asimi)
                if not y.ok:
                    return y
            return y
        return self.ham(" ".join([jeton[0]] + [tirnakla(j) for j in jeton[1:]]), zaman_asimi)

    def oldur(self):
        pid = self.canli()
        if not pid:
            return
        if self.surec is not None and self.surec.pid == pid:
            self.surec.kill()
            self.surec.wait()
        else:
            os.kill(pid, signal.SIGTERM if WIN else signal.SIGKILL)

    def bitir(self):
        """Nazikce kapatir; True: kendi kapandi, False: oldurmek gerekti."""
        if not self.canli():
            return True
        try:
            self.ham("cik", 30)
        except SurucuHatasi:
            pass
        for _ in range(200):
            if not self.canli():
                return True
            time.sleep(0.05)
        self.oldur()
        return False


# --- komut satiri -------------------------------------------------------------------------------------------
def _bas(y):
    print(y.metin if y.ok or y.ozet.startswith("HATA") else y.metin + "\nHATA")
    return 0 if y.ok else 1


def _baslat(o, argv):
    size, ek, i = "1600x900", [], 0
    while i < len(argv):
        if argv[i] in ("--size", "--dizin") and i + 1 >= len(argv):
            raise SurucuHatasi(argv[i] + " bir deger ister")
        if argv[i] == "--size":
            size = argv[i + 1]
            i += 2
        elif argv[i] == "--dizin":
            o = Oturum(argv[i + 1])
            i += 2
        elif argv[i] == "--":
            ek += argv[i + 1:]
            break
        else:
            ek.append(argv[i])
            i += 1
    if o.canli():
        print(f"onceki oturum kapatiliyor (pid {o.canli()})")
    pid = o.baslat(size, ek)
    print(f"hazir: pid {pid}, {size}, dizin {o.dizin}")
    return 0


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__)
        return 2
    for a in (sys.stdout, sys.stderr):
        if hasattr(a, "reconfigure"):
            a.reconfigure(encoding="utf-8", errors="replace")
    o, k = Oturum(), argv[0]
    try:
        if k == "baslat":
            return _baslat(o, argv[1:])
        if k == "bitir":
            if not o.canli():
                print("calismiyor")
                return 0
            ok = o.bitir()
            print("kapandi" if ok else "kapanmadi, olduruldu")
            return 0 if ok else 1
        if k == "gunluk":
            print(o.gunluk(60))
            return 0
        if k == "-":
            for satir in sys.stdin:
                if not satir.strip() or satir.lstrip().startswith("#"):
                    continue
                print("> " + satir.strip())
                if _bas(o.ham(satir)):
                    return 1
            return 0
        return _bas(o.komut(*argv))
    except SurucuHatasi as e:
        print(f"HATA: {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
