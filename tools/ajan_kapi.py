#!/usr/bin/env python3
"""Yapay zeka denetim kapisi (docs/YAPAY-ZEKA.md): canli oturum + sahne komutlari + MCP sunucusu, uctan uca.

  tools/ajan_kapi.py [cikti-dizini]      ED=<engine_editor> ile ikili secilir

Her madde once KIRILAN bir davranisi olcer (Tuzaklar 8fk); beklenen HATA'lar pozitif kontroldur. Cikis 0/1.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arayuz import KOK, Oturum, SurucuHatasi  # noqa: E402

D = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix="ajan_kapi_"))
os.makedirs(D, exist_ok=True)
os.environ["XDG_CONFIG_HOME"] = os.path.join(D, "ayar")      # kullanicinin son dosyalar listesine yazma
ED = os.environ.get("ED") or os.path.join(KOK, "yapi", "engine_editor" + (".exe" if os.name == "nt" else ""))
VARLIKLAR = os.path.join(D, "assets")
if not os.path.isdir(VARLIKLAR):
    shutil.copytree(os.path.join(KOK, "tests", "assets"), VARLIKLAR)
SAHNE = os.path.join(VARLIKLAR, "editor.sahne")
kirmizi = 0


def olc(ad, kosul, ayrinti=""):
    global kirmizi
    if not kosul:
        kirmizi += 1
    print(f"  {'tamam  ' if kosul else 'KIRMIZI'} {ad}" + (f": {ayrinti}" if ayrinti and not kosul else ""))


def hata_verir(o, ad, parca, *jeton):
    y = o.ham(jeton[0]) if len(jeton) == 1 else o.komut(*jeton)
    olc(ad, not y.ok and parca in y.metin, y.metin[:200])


def durum(o):
    return json.loads(o.komut("durum").satirlar[0])


def varlik(o, ad):
    return next((v for v in (json.loads(s) for s in o.komut("varliklar").satirlar[:-1]) if v["ad"] == ad), None)


def surucu(o):
    print("surucu protokolu")
    hata_verir(o, "yazim hatali secenek reddedilir", "pencre=Menu", 'tikla "Dosya" pencre=Menu')
    hata_verir(o, "bozuk sayi reddedilir", "sira=abc", 'tikla "Dosya" sira=abc')
    hata_verir(o, "fazla arguman reddedilir", "fazla", "tus F1 F2")
    hata_verir(o, "bilinmeyen komut yardimi soyler", "yardim", "uydurma")
    for bos in ("# yorum satiri", ""):
        olc(f"{bos or 'bos satir'} yanitlanir, oturum bozulmaz", o.ham(bos, 10).ok and o.komut("bekle", 1, zaman_asimi=10).ok)
    y = o.komut("bekle", 130)
    olc("uzun bekle kesilmez", y.ok and "130 kare" in y.metin, y.metin)
    y = o.komut("yaz", "x" * 5000)
    olc("tasan yaz HATA (sonu sessizce kaybolmaz)", not y.ok and "en cok" in y.metin, y.metin[:100])
    olc("tus basili tut", o.komut("tus", "W", "kare=5").ok and o.komut("tus_bas", "W").ok and o.komut("tus_birak").ok)
    hata_verir(o, "basili olmayan tus birakilamaz", "basili degil", "tus_birak W")
    # Paralel istemciler: her biri KENDI yanitini almali.
    sonuc, n = [], 6
    ts = [threading.Thread(target=lambda i=i: sonuc.extend((i, o.komut("varliklar", f"yok_{i}_{k}").ozet, k) for k in range(5))) for i in range(n)]
    olaylar = [threading.Thread(target=lambda i=i: sonuc.append((i, o.komut("varlik", f"#{i}").satirlar[0], None))) for i in range(n)]
    for t in ts + olaylar:
        t.start()
    for t in ts + olaylar:
        t.join()
    adlar = [json.loads(s)["ad"] for s in o.komut("varliklar").satirlar[:-1]]
    tek = [(i, s) for i, s, k in sonuc if k is None]
    olc("paralel istemciler karismaz", len(sonuc) == n * 6 and len(tek) == n and all(s == f'nesne "{adlar[i]}"' for i, s in tek), str(tek))
    buyuk = "@uzun.1 varlik_ekle " + "a" * 20000 + "\n"
    o._ekle(buyuk.encode())
    t0 = time.monotonic()
    y = None
    while y is None and time.monotonic() - t0 < 5:
        y = next((s for s in o._yanit_oku().decode("utf-8", "replace").splitlines() if s.startswith(".son") and s.endswith("@uzun.1")), None)
        time.sleep(0.02)
    olc("siniri asan satir HATA ile yanitlanir", y is not None and " HATA " in y, str(y))
    olc("ve oturum surer", o.komut("bekle", 1, zaman_asimi=10).ok)


def sahne(o):
    print("sahne komutlari")
    p0, p1 = o.yol("once.sahne"), o.yol("sonra.sahne")
    oku = lambda p: open(p, encoding="utf-8").read()  # noqa: E731
    olc("sahne_yaz", o.komut("sahne_yaz", p0).ok)
    d0 = durum(o)
    olc("varlik_ekle", o.komut("varlik_ekle", "Kule Ağacı", "konum 2 1 0", "olcek 1 4 1", "model ilkel 10 1 1 1").ok)
    v = varlik(o, "Kule Ağacı")
    olc("varliklar: konum + ekran yeri", v and v["dunya"] == [2, 1, 0] and v["ekran"] and v.get("secili"), str(v))
    olc("komut: secimi temizle", o.komut("sec").ok and not durum(o)["secili"])
    # Ekran koordinati GERCEK: oraya tiklamak o varligi secer.
    o.komut("tikla", *map(str, v["ekran"]))
    olc("verilen piksele tiklamak varligi secer", durum(o)["secili"] == ["Kule Ağacı"], str(durum(o)["secili"]))
    olc("ebeveyn adla", o.komut("varlik_ayarla", "Kule Ağacı", 'ebeveyn "kure_1"', "govde kure 0.5 dinamik").ok
        and varlik(o, "Kule Ağacı")["ebeveyn"] == "kure_1")
    hata_verir(o, "gecersiz deger reddedilir", "konum 1 x 3", "varlik_ayarla", "Kule Ağacı", "konum 1 x 3")
    hata_verir(o, "olmayan ilkel reddedilir", "ilkel 9", "varlik_ayarla", "kure_1", "model ilkel 9 1 1 1")
    hata_verir(o, "olmayan varlik benzerini soyler", "Kule Ağacı", "varlik", "Kule")
    olc("varlik_sil", o.komut("varlik_sil", "Kule Ağacı").ok and varlik(o, "Kule Ağacı") is None)
    olc("dunya", o.komut("dunya", "zaman 6 3", "isik-gunes 0.2").ok and "zaman 6 3" in o.komut("dunya").metin)
    metin = oku(p0).replace('nesne "kure_2"\n  konum 0 1.2 -8.5', 'nesne "kure_2"\n  konum 0 9 -8.5')
    with open(p1, "w", encoding="utf-8", newline="\n") as f:
        f.write(metin + 'nesne "ek"\n  isik 1 1 1 2 5 spot\nson\n')
    y = o.komut("sahne_uygula", p1)
    olc("sahne_uygula fark sayar", y.ok and "1 degisti, 1 eklendi, 0 silindi, dunya degisti" in y.metin, y.metin)
    n = durum(o)["geri_al"] - d0["geri_al"]
    olc("her komut TEK geri al adimi", n == 5, f"{n} adim")
    for _ in range(n):
        o.komut("komut", "duzen.geri_al")
    o.komut("sahne_yaz", p1)
    olc("geri al sahneyi bayt bayt eski haline getirir", oku(p0) == oku(p1))
    hata_verir(o, "bozuk sahne metni reddedilir (satirla)", "satir 1", "sahne_uygula", os.path.join(VARLIKLAR, "checker_cube.gltf"))
    hata_verir(o, "kirli sahne korunur", "zorla", "sahne_ac", SAHNE)
    hata_verir(o, "etkin olmayan komut HATA", "etkin degil", "komut", "oynat.duraklat")
    hata_verir(o, "basarisiz kayit HATA doner", "KAYDEDILEMEDI", "sahne_kaydet", os.path.join(D, "yok", "x.sahne"))
    olc("ve konsolda hata duzeyinde", "KAYDEDILEMEDI" in o.komut("konsol", "hata").metin)
    ornek = oku(os.path.join(KOK, "docs", "SAHNE-BICIMI.md")).split("```sahne\n", 1)[1].split("```", 1)[0]
    with open(p1, "w", encoding="utf-8", newline="\n") as f:
        f.write(ornek)
    y = o.komut("sahne_uygula", p1)
    olc("SAHNE-BICIMI.md ornegi uygulanir", y.ok and len(o.komut("varliklar").satirlar) - 1 == ornek.count("nesne "), y.metin)
    o.komut("komut", "duzen.geri_al")
    hedef = os.path.join(VARLIKLAR, "cikti.sahne")
    olc("sahne_kaydet", o.komut("sahne_kaydet", hedef).ok and not durum(o)["kirli"] and oku(hedef) == oku(p0))
    hata_verir(o, "bozuk model tabloda kalmaz", "yuklenemedi", "kaynak_ekle", "bozuk_kapi.gltf")
    olc("(kaynak sayisi ayni)", o.komut("kaynaklar").ozet.startswith("tamam: 3 kaynak"), o.komut("kaynaklar").ozet)
    # Oynarken canli fizik: dusen kup asagi iner, durdurunca yazar konumuna doner.
    y0 = varlik(o, "kup_dusen")["dunya"][1]
    o.komut("komut", "oynat.baslat_durdur")
    o.komut("bekle", 40)
    y1 = varlik(o, "kup_dusen")["dunya"][1]
    o.komut("komut", "oynat.baslat_durdur")
    o.komut("bekle", 5)
    olc("oynarken canli konum", y1 < y0 - 0.2 and varlik(o, "kup_dusen")["dunya"][1] == y0, f"{y0} -> {y1}")


TUS_BETIGI = """int g_tus_say = 0;
func tus_say_guncelle(int v, float dt) { if (tus("D")) { g_tus_say = g_tus_say + 1; } }
func tus_say_bitir(int v) { print("[tus_say] D kare: " + str(g_tus_say)); }
"""


def _oyna(oyuncu, cikti):
    """Uretilmis arena oyununu F5 ile ac, D tusunu basili tut, durdur; Konsol metnini dondur."""
    kok = os.path.join(D, "oyun_" + oyuncu)
    shutil.rmtree(kok, ignore_errors=True)       # onceki kosumun uretilmis kopyasi
    o = Oturum(os.path.join(D, "oturum_oyun_" + oyuncu))
    try:
        subprocess.run([ED, "--yeni-oyun", kok, "--kimlik", "ajan_kapi", "--onek", "AJK", "--tr", "Ajan", "--en", "Agent"],
                       cwd=KOK, capture_output=True, timeout=60, check=True)
        os.makedirs(os.path.join(kok, "assets", "betikler"), exist_ok=True)
        with open(os.path.join(kok, "assets", "betikler", "tus_say.tpr"), "w", encoding="utf-8") as f:
            f.write(TUS_BETIGI)
        o.baslat("1280x720", ["--scene", os.path.join(kok, "assets", "arena.sahne")], editor=ED, ortam={"TULPAR_GOMULU_OYUNCU": oyuncu})
        y = o.komut("varlik_ayarla", "zemin", 'betik "betikler/yok.tpr" etkin')
        cikti["eksik"] = y.metin
        o.komut("varlik_ayarla", "zemin", 'betik "betikler/tus_say.tpr" etkin')
        o.komut("sahne_kaydet")
        o.komut("komut", "oynat.baslat_durdur")
        t0 = time.monotonic()
        while time.monotonic() - t0 < 120 and not durum(o)["oyun_kare_geldi"]:
            time.sleep(0.25)
        g = durum(o)["gorunum"]
        o.komut("bekle", 10)
        o.komut("tikla", str(int(g[0] + g[2] / 2)), str(int(g[1] + g[3] / 2)))
        o.komut("tus", "D", "kare=20")
        o.komut("komut", "oynat.baslat_durdur")
        for _ in range(40):
            if durum(o)["oyun"] != "calisiyor":
                break
            o.komut("bekle", 5)
        o.komut("bekle", 5)
        cikti["konsol"] = o.komut("konsol").metin
    except (SurucuHatasi, OSError, subprocess.SubprocessError) as e:
        cikti["konsol"] = f"KOSMADI: {e}"
    finally:
        o.bitir()


def oyun():
    print("gomulu oyun (F5)")
    if not shutil.which("tulpar"):
        print("  ATLANDI: tulpar derleyicisi PATH'te yok (tools/tulpar_indir.sh) — oyuna giden tuslar OLCULMEDI")
        return
    c = {"1": {}, "0": {}}
    ts = [threading.Thread(target=_oyna, args=(k, c[k])) for k in c]
    for t in ts:
        t.start()
    for t in ts:
        t.join()
    k1, k0 = c["1"].get("konsol", ""), c["0"].get("konsol", "")
    m = re.search(r"D kare: (\d+)", k1)
    olc("basili tus oyunun betigine ulasir", m is not None and int(m.group(1)) >= 5, m.group(0) if m else k1[-400:])
    olc("oyun OYUNCUYLA acilir (otopilot kapali: acilis ekrani gelir)", "acilis: basladi" in k1, k1[-400:])
    olc("pozitif kontrol: TULPAR_GOMULU_OYUNCU=0 otopilot acar", "D kare:" in k0 and "acilis: basladi" not in k0, k0[-400:])
    olc("dosyasi olmayan betik hemen UYARI verir", "UYARI" in c["1"].get("eksik", "") and "yok.tpr" in c["1"]["eksik"], str(c["1"].get("eksik")))


def cokme(o):
    print("cokme ve kapanis")
    pid = o.canli()
    os.kill(pid, 9)      # bu surecin cocugu: beklenmezse ZOMBI kalir, `kill(pid, 0)` onu canli sanardi
    baska = Oturum(o.dizin)
    t0 = time.monotonic()
    while baska.canli() and time.monotonic() - t0 < 3:
        time.sleep(0.02)
    try:
        baska.ham("durum", 5)
        olc("cokmus editor hemen bildirilir", False, "yanit geldi?")
    except SurucuHatasi:
        olc("cokmus editor hemen bildirilir", time.monotonic() - t0 < 4)
    olc("ayni dizinde yeniden acilir", o.baslat("1280x720", ["--scene", SAHNE]) != pid and durum(o)["varlik"] > 0)
    olc("nazik kapanis", o.bitir() and not o.canli())


def mcp():
    print("mcp sunucusu")
    env = {k: v for k, v in os.environ.items() if k != "TULPAR_ARAYUZ_DIZIN"}
    p = subprocess.Popen([sys.executable, os.path.join(KOK, "tools", "mcp_sunucu.py")], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env)

    def gonder(m):
        p.stdin.write((m if isinstance(m, str) else json.dumps(m)).encode() + b"\n")
        p.stdin.flush()

    def iste(i, yontem, **a):
        gonder({"jsonrpc": "2.0", "id": i, "method": yontem, "params": a})
        return json.loads(p.stdout.readline())

    def arac(ad, **a):
        r = iste(9, "tools/call", name=ad, arguments=a)["result"]
        return not r["isError"], r["content"][0]
    r = iste(1, "initialize", protocolVersion="2025-06-18", capabilities={}, clientInfo={"name": "kapi", "version": "0"})
    olc("initialize", r["result"]["protocolVersion"] == "2025-06-18" and "tools" in r["result"]["capabilities"])
    gonder({"jsonrpc": "2.0", "method": "notifications/initialized"})
    r = iste("s2", "tools/list")      # bildirim yanitlansaydi siradaki yanit kayardi
    araclar = {t["name"]: t for t in r["result"]["tools"]}
    olc("tools/list", r["id"] == "s2" and len(araclar) > 20 and all(t["inputSchema"]["type"] == "object" for t in araclar.values()))
    gonder("{bozuk")
    olc("bozuk JSON -32700", json.loads(p.stdout.readline())["error"]["code"] == -32700)
    olc("bilinmeyen yontem -32601", iste(3, "yok/yontem")["error"]["code"] == -32601)
    ok, c = arac("varlik_listele")
    olc("editor kapaliyken aciklayan hata", not ok and "baslat" in c["text"], str(c))
    olc("editor_baslat", arac("editor_baslat", sahne=SAHNE, boyut="1280x720")[0])
    ok, c = arac("varlik_ayarla", varlik="kure_1", satir=["konum 1 1 1"])
    olc("bilinmeyen arguman reddedilir", not ok and "satir" in c["text"], str(c))
    olc("varlik_ayarla", arac("varlik_ayarla", varlik="kure_1", satirlar=["konum 1 5 1"])[0] and "konum 1 5 1" in arac("varlik_oku", varlik="kure_1")[1]["text"])
    ok, c = arac("sahne_oku")
    ok2, c2 = arac("sahne_uygula", metin=c["text"])
    olc("sahne_oku -> sahne_uygula degisiklik yapmaz", ok and ok2 and "0 degisti, 0 eklendi, 0 silindi, dunya ayni" in c2["text"], str(c2))
    ok, c = arac("ekran")
    olc("ekran PNG", ok and c["mimeType"] == "image/png" and c["data"].startswith("iVBOR"))
    ok, c = arac("arayuz", komutlar=["bekle 1", "uydurma", "bekle 1"])
    olc("arayuz ilk hatada durur", not ok and "1 komut kosmadi" in c["text"], str(c))
    for k in araclar["rehber"]["inputSchema"]["properties"]["konu"]["enum"]:
        ok, c = arac("rehber", konu=k)
        olc(f"rehber {k}", ok and len(c["text"]) > 1000)
    olc("kirli sahnede editor_bitir reddeder", not arac("editor_bitir")[0])
    pid = None
    if os.path.isdir("/proc"):
        pid = int(subprocess.run(["pgrep", "-P", str(p.pid)], capture_output=True, text=True).stdout.split()[0])
    p.stdin.close()                  # istemci gitti: sunucu kapanir ve editoru ARKADA BIRAKMAZ
    olc("istemci gidince sunucu kapanir", p.wait(30) == 0)
    if pid:
        olc("ve editor surecini de kapatir", not os.path.exists(f"/proc/{pid}"))


def argumanlar():
    print("engine_editor argumanlari")

    def kos(*a):
        r = subprocess.run([ED, *a], cwd=KOK, capture_output=True, text=True, errors="replace", timeout=60)
        return r.returncode, r.stdout + r.stderr
    kod, m = kos("--headles", "3")
    olc("yazim hatali secenek cikis 2", kod == 2 and "--headles" in m, f"{kod} {m[-200:]}")
    kod, m = kos("--headless", "2", "--kapisiz", os.path.join(VARLIKLAR, "yok.sahne"))
    olc("ciplak yol sahnedir: olmayan dosya sessiz degil", kod != 0, str(kod))
    kod, m = kos("--headless", "2", "--kapisiz", os.path.join(VARLIKLAR, "cokgen_boolean.sahne"))
    olc("ciplak yol o sahneyi acar", kod == 0 and "cokgen_boolean.sahne" in m, f"{kod} {m[-300:]}")


def main():
    if not os.path.isfile(ED):
        print(f"HATA: {ED} yok")
        return 2
    with open(os.path.join(VARLIKLAR, "bozuk_kapi.gltf"), "w") as f:
        f.write("{}")
    o = Oturum(os.path.join(D, "oturum"))
    try:
        o.baslat("1600x900", ["--scene", SAHNE], editor=ED)
        surucu(o)
        sahne(o)
        if os.name != "nt":
            cokme(o)
    except SurucuHatasi as e:
        olc("canli oturum", False, str(e))
    finally:
        o.bitir()
    mcp()
    argumanlar()
    oyun()
    print("ajan kapisi: " + (f"{kirmizi} KIRMIZI" if kirmizi else "YESIL"))
    return 1 if kirmizi else 0


if __name__ == "__main__":
    sys.exit(main())
