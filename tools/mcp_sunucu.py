#!/usr/bin/env python3
"""Tulpar Engine MCP sunucusu (docs/YAPAY-ZEKA.md): yapay zeka istemcileri editoru ARACLARLA surer.

Stdio uzerinden JSON-RPC 2.0 (satir basina bir ileti). Bagimlilik yok: standart kutuphane + tools/arayuz.py.
Depo kokundeki .mcp.json bu sunucuyu tanitir; oyun projeleri kendi .mcp.json + tools/yapay_zeka.py ile gelir
(TULPAR_PROJE: goreli yollar ve varsayilan sahne projeninkidir). Her sunucu sureci KENDI editor oturumunu acar (gecici dizin); iki
ajan birbirinin editorunu kapatmaz. TULPAR_ARAYUZ_DIZIN verilirse o oturum kullanilir (arayuz.py ile ortak).

stdout yalniz protokoldur; tanilama stderr'e gider.
"""
import atexit
import base64
import json
import os
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True      # kurulu pakete __pycache__ yazma (salt okunur olabilir, manifesti bozar)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arayuz import KOK, PROJE, Oturum, SurucuHatasi  # noqa: E402

SURUMLER = ("2025-06-18", "2025-03-26", "2024-11-05")

_ortak = os.environ.get("TULPAR_ARAYUZ_DIZIN")
_gecici = None if _ortak else tempfile.mkdtemp(prefix="tulpar_mcp_")
O = Oturum(_ortak or _gecici)


class AracHatasi(Exception):
    pass


def metin(s):
    return [{"type": "text", "text": s if s else "tamam"}]


def yolla(*jeton, zaman_asimi=180.0):
    """Surucu komutu; HATA'da AracHatasi (istemciye isError olarak doner)."""
    y = O.komut(*jeton, zaman_asimi=zaman_asimi)
    if not y.ok:
        raise AracHatasi(y.metin or "HATA")
    return y


def tam_yol(p):
    """Goreli yollar proje kokune goredir (editorun calisma dizini); motor deposunda proje = depo."""
    return p if os.path.isabs(p) else os.path.join(PROJE, p)


# --- araclar ------------------------------------------------------------------------------------------------
ARACLAR = {}


def arac(ad, aciklama, ozellik=None, zorunlu=(), oku=False, yikici=False):
    def sar(f):
        ARACLAR[ad] = (f, {
            "name": ad,
            "description": aciklama,
            "inputSchema": {"type": "object", "properties": ozellik or {}, "required": list(zorunlu),
                            "additionalProperties": False},
            "annotations": {"readOnlyHint": oku, "destructiveHint": yikici, "openWorldHint": False},
        })
        return f
    return sar


def dize(a):
    return {"type": "string", "description": a}


def dizeler(a, en_az=0):
    return {"type": "array", "items": {"type": "string"}, "minItems": en_az, "description": a}


VARLIK = dize('Varlik adi ("Kup 2") ya da "#indeks". Ayni ad birden cok varlikta varsa hata indeksleri soyler.')


@arac("editor_baslat", "Penceresiz editoru acar (pencere gorunmez, GPU sart degil). Diger araclardan once cagrilir. "
      "Acik oturum varsa yerine gecer: kaydedilmemis degisiklik kaybolur. Doner: durum JSON'u.",
      {"sahne": dize(".sahne dosyasi (goreli yol proje kokune gore). Verilmezse projenin ana sahnesi."),
       "boyut": dize('Ekran olcusu, or. "1600x900" (varsayilan)')}, yikici=True)
def _(sahne=None, boyut="1600x900"):
    ek = []
    if sahne:
        ek = ["--scene", tam_yol(sahne)]
        if not os.path.isfile(ek[1]):
            raise AracHatasi(f"sahne dosyasi yok: {ek[1]}")
    O.baslat(boyut, ek)
    return metin(yolla("durum").metin)


@arac("editor_bitir", "Editoru kapatir. Kaydedilmemis degisiklik varsa reddeder; atmak icin zorla=true.",
      {"zorla": {"type": "boolean", "description": "Kaydedilmemis degisikligi at"}}, yikici=True)
def _(zorla=False):
    if not O.canli():
        return metin("zaten kapali")
    if not zorla and json.loads(yolla("durum").satirlar[0]).get("kirli"):
        raise AracHatasi("kaydedilmemis degisiklik var: once sahne_kaydet, ya da zorla=true")
    return metin("kapandi" if O.bitir() else "yanit vermedi, olduruldu")


@arac("editor_durum", "JSON: acik sahne, kirli mi, secim, oynatma/oyun durumu, acik kipli pencere, kamera, konsol sayaclari, "
      "durum cubugu.", oku=True)
def _():
    return metin(yolla("durum").metin)


@arac("editor_komutlar", "Editor komutlarini listeler (anahtar, ad, su an etkin mi, kisayol, aciklama).",
      {"suzgec": dize("Anahtar ya da adda gecen metin")}, oku=True)
def _(suzgec=None):
    return metin(yolla("komutlar", *([suzgec] if suzgec else [])).metin)


@arac("editor_komut", 'Bir editor komutunu anahtariyla calistirir: "duzen.geri_al", "duzen.yinele", "oynat.baslat_durdur" ... '
      "(liste: editor_komutlar). Komut su an etkin degilse hata doner.", {"anahtar": dize("Komut anahtari")}, ("anahtar",), yikici=True)
def _(anahtar):
    return metin(yolla("komut", anahtar).metin)


@arac("varlik_listele", "Sahnedeki varliklar, satir basina bir JSON: indeks, ad, ebeveyn, bilesenler, dunya konumu, dunya sinir kutusu "
      "[min,max] ve ekrandaki pikseli (gorunmuyorsa null). Oynarken fizikteki CANLI konum.",
      {"suzgec": dize("Adda gecen metin")}, oku=True)
def _(suzgec=None):
    return metin(yolla("varliklar", *([suzgec] if suzgec else [])).metin)


@arac("varlik_oku", "Bir varligin butun alanlari, .sahne metni olarak (varlik_ayarla ayni satirlari alir).", {"varlik": VARLIK},
      ("varlik",), oku=True)
def _(varlik):
    return metin(yolla("varlik", varlik).metin)


SATIRLAR = ('.sahne satirlari, her biri ayri oge: "konum 1 2 3", "donus 0 90 0", "olcek 1 1 1", "govde kutu 0.5 0.5 0.5 dinamik", '
            '"model ilkel 10". Ayni anahtarli satirin yerine gecer, yoksa eklenir. Basina "-" koymak siler: "-govde". '
            'Bicim: rehber(konu="sahne").')


@arac("varlik_ayarla", "Varligin alanlarini degistirir (tek geri al adimi). Gecersiz satir reddedilir ve hicbir sey degismez.",
      {"varlik": VARLIK, "satirlar": dizeler(SATIRLAR, 1)}, ("varlik", "satirlar"))
def _(varlik, satirlar):
    return metin(yolla("varlik_ayarla", varlik, *satirlar).metin)


@arac("varlik_ekle", "Yeni varlik ekler ve secer (tek geri al adimi). Ad benzersiz olmali.",
      {"ad": dize("Varlik adi (en cok 31 bayt)"), "satirlar": dizeler(SATIRLAR)}, ("ad",))
def _(ad, satirlar=()):
    return metin(yolla("varlik_ekle", ad, *satirlar).metin)


@arac("varlik_sil", "Varliklari siler (tek geri al adimi).", {"varliklar": dizeler('Adlar ya da "#indeks"', 1)}, ("varliklar",), yikici=True)
def _(varliklar):
    return metin(yolla("varlik_sil", *varliklar).metin)


@arac("varlik_sec", "Secimi ayarlar; bos liste secimi temizler. Ilk varlik ana secilidir (denetci onu gosterir).",
      {"varliklar": dizeler('Adlar ya da "#indeks"')}, ("varliklar",))
def _(varliklar):
    return metin(yolla("sec", *varliklar).metin)


@arac("dunya", 'Sahnenin dunya satirlarini okur; `satirlar` verilirse degistirir (tek geri al): "isik-yon 0.5 1 0.3", "isik-gunes 0.9", '
      '"zaman 18 2.5", "sis acik 3 0.02 5 120 0.08 0 0.7 0.76 0.84 0.5". Bicim: rehber(konu="sahne").', {"satirlar": dizeler("Dunya satirlari")})
def _(satirlar=()):
    return metin(yolla("dunya", *satirlar).metin)


@arac("sahne_oku", "Bellekteki sahnenin TAM .sahne metni (kaydedilmemis degisiklikler dahil).", oku=True)
def _():
    p = O.yol("sahne_oku.sahne")
    yolla("sahne_yaz", p)
    with open(p, encoding="utf-8") as f:
        return metin(f.read())


@arac("sahne_uygula", "Tam bir .sahne metnini acik sahneye uygular; fark tek geri al adimidir. Cok sayida degisiklik icin en iyi yol: "
      "sahne_oku -> duzenle -> sahne_uygula. Metinde olmayan varlik SILINIR. Gecersiz metin reddedilir (satir numarasiyla).",
      {"metin": dize("Tam .sahne metni")}, ("metin",), yikici=True)
def _(**a):
    p = O.yol("sahne_uygula.sahne")
    if O.canli():
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(a["metin"])
    return metin(yolla("sahne_uygula", p).metin)


@arac("sahne_ac", "Baska bir .sahne acar. Kaydedilmemis degisiklik varsa reddeder; atmak icin zorla=true.",
      {"yol": dize("Goreli yol proje kokune gore"), "zorla": {"type": "boolean"}}, ("yol",), yikici=True)
def _(yol, zorla=False):
    return metin(yolla("sahne_ac", tam_yol(yol), *(["zorla"] if zorla else [])).metin)


@arac("sahne_yeni", "Bos, adsiz sahne. Kaydedilmemis degisiklik varsa reddeder; atmak icin zorla=true.",
      {"zorla": {"type": "boolean"}}, yikici=True)
def _(zorla=False):
    return metin(yolla("sahne_yeni", *(["zorla"] if zorla else [])).metin)


@arac("sahne_kaydet", "Sahneyi diske yazar. yol verilirse farkli kaydeder (acik dosya o olur).",
      {"yol": dize(".sahne yolu (goreli yol proje kokune gore)")}, yikici=True)
def _(yol=None):
    return metin(yolla("sahne_kaydet", *([tam_yol(yol)] if yol else [])).metin)


@arac("kaynaklar", "Sahnenin model ve doku tablosu: indeks (`model kaynak N` satirindaki N), yol, sinir kutusu, animasyon klipleri.", oku=True)
def _():
    return metin(yolla("kaynaklar").metin)


@arac("kaynak_ekle", "Dosyayi sahnenin kaynak ya da doku tablosuna ekler ve indeksini doner. Dosya sahnenin dizininde durmali.",
      {"yol": dize("Sahne dizinine goreli yol, or. kutu.gltf"), "tur": {"type": "string", "enum": ["model", "doku"]}}, ("yol", "tur"))
def _(yol, tur):
    return metin(yolla("kaynak_ekle" if tur == "model" else "doku_ekle", yol).metin)


@arac("kamera", "Sahne kamerasini okur; alti deger verilirse ayarlar. Yaw/pitch radyan, uzaklik metre.",
      {"hedef": {"type": "array", "items": {"type": "number"}, "minItems": 3, "maxItems": 3, "description": "Bakilan dunya noktasi"},
       "yaw": {"type": "number"}, "pitch": {"type": "number"}, "uzaklik": {"type": "number"}})
def _(hedef=None, yaw=None, pitch=None, uzaklik=None):
    if (hedef, yaw, pitch, uzaklik) == (None,) * 4:
        return metin(yolla("kamera").metin)
    k = json.loads(yolla("durum").satirlar[0])["kamera"]      # verilmeyen alan oldugu gibi kalir
    v = [*(hedef or k["hedef"]), *(k[a] if b is None else b for a, b in (("yaw", yaw), ("pitch", pitch), ("uzaklik", uzaklik)))]
    return metin(yolla("kamera", *(repr(float(x)) for x in v)).metin)


@arac("ekran", "Editorun ekran goruntusu (PNG). Yaptigin degisikligi gozle dogrula.", oku=True)
def _():
    yolla("ekran", "mcp_ekran")
    with open(O.yol("mcp_ekran.png"), "rb") as f:
        return [{"type": "image", "data": base64.b64encode(f.read()).decode("ascii"), "mimeType": "image/png"}]


@arac("arayuz_ogeler", "Ekrandaki arayuz ogeleri (etiket, pencere, piksel, durum) ya da metin=true ile cizilen metinler.",
      {"suzgec": dize("Etikette gecen metin"), "pencere": dize("Yalniz bu pencere"), "metin": {"type": "boolean"}}, oku=True)
def _(suzgec=None, pencere=None, metin=False):
    return globals()["metin"](yolla("metinler" if metin else "ogeler", *([suzgec] if suzgec else []),
                                    *([f"pencere={pencere}"] if pencere else [])).metin)


@arac("arayuz", 'Ham surucu komutlari, sirayla: \'tikla "Dosya"\', "tus Ctrl+Z", "tus W kare=60", "surukle 800 450 100 0", \'yaz "metin"\', '
      '"bekle 30", \'dogrula_metin "Kaydedildi"\' ... Ilk hatada durur. Sahneyi degistirmek icin once varlik_*/sahne_* araclarini kullan. '
      '"yardim" komutu tam listeyi verir.', {"komutlar": dizeler("Her oge tek komut satiri", 1)}, ("komutlar",), yikici=True)
def _(komutlar):
    cikti = []
    for i, k in enumerate(komutlar):
        y = O.ham(k)
        cikti.append(f"> {k}\n{y.metin}")
        if not y.ok:
            raise AracHatasi("\n".join(cikti) + f"\n(durdu: {len(komutlar) - i - 1} komut kosmadi)")
    return metin("\n".join(cikti))


@arac("konsol", "Editor Konsolu, satir basina JSON (motor, sahne, oyun ve betik iletileri). `sonra`: yalniz bu seq'ten yenileri.",
      {"sonra": {"type": "integer", "minimum": 0}, "duzey": {"type": "string", "enum": ["bilgi", "uyari", "hata"]}}, oku=True)
def _(sonra=None, duzey=None):
    return metin(yolla("konsol", *([sonra] if sonra is not None else []), *([duzey] if duzey else [])).metin)


REHBER = {"sahne": "docs/SAHNE-BICIMI.md", "yapay_zeka": "docs/YAPAY-ZEKA.md", "surucu": "docs/ARAYUZ-SURUCUSU.md", "tulpar": "tulpar/README.md"}


@arac("rehber", "Basvuru belgesi: sahne (.sahne satir bicimi), yapay_zeka (calisma akisi), surucu (ham arayuz komutlari), tulpar (oyun betigi API'si).",
      {"konu": {"type": "string", "enum": list(REHBER)}}, ("konu",), oku=True)
def _(konu):
    with open(os.path.join(KOK, REHBER[konu]), encoding="utf-8") as f:
        return metin(f.read())


# --- protokol -----------------------------------------------------------------------------------------------
TURLER = {"string": str, "boolean": bool, "array": list, "object": dict}


def denetle(sema, a):
    """Sema denetimi (istemci yapmayabilir): yazim hatali alan sessizce yok sayilmaz."""
    for k in sema["required"]:
        if k not in a:
            raise AracHatasi(f"eksik arguman: {k}")
    for k, v in a.items():
        s = sema["properties"].get(k)
        if s is None:
            raise AracHatasi(f"bilinmeyen arguman: {k} (var olanlar: {', '.join(sema['properties']) or 'yok'})")
        t = s["type"]
        uygun = (isinstance(v, (int, float)) if t == "number" else isinstance(v, int) if t == "integer" else isinstance(v, TURLER[t]))
        if not uygun or (t in ("number", "integer") and isinstance(v, bool)):
            raise AracHatasi(f"{k}: {t} olmali")
        if "enum" in s and v not in s["enum"]:
            raise AracHatasi(f"{k}: {' | '.join(s['enum'])} olmali")
        if t == "array":
            if not all(isinstance(x, str) if s["items"]["type"] == "string" else isinstance(x, (int, float)) and not isinstance(x, bool) for x in v):
                raise AracHatasi(f"{k}: her oge {s['items']['type']} olmali")
            if len(v) < s.get("minItems", 0) or len(v) > s.get("maxItems", 1 << 30):
                raise AracHatasi(f"{k}: oge sayisi uygun degil ({len(v)})")


def cagir(ad, a):
    f, tanim = ARACLAR[ad]
    try:
        denetle(tanim["inputSchema"], a)
        return {"content": f(**a), "isError": False}
    except (AracHatasi, SurucuHatasi, OSError, UnicodeError) as e:
        return {"content": metin(str(e)), "isError": True}


class RpcHatasi(Exception):
    def __init__(self, kod, ileti):
        super().__init__(ileti)
        self.kod = kod


def isle(yontem, p):
    if yontem == "initialize":
        istenen = p.get("protocolVersion")
        return {"protocolVersion": istenen if istenen in SURUMLER else SURUMLER[0], "capabilities": {"tools": {}},
                "serverInfo": {"name": "tulpar-engine", "version": "1.0.0"},
                "instructions": "Tulpar Engine editorunu surer. Once editor_baslat. Sahneyi varlik_*/sahne_* araclariyla degistir (adla, "
                                "geri alinabilir), ekran ile gozle dogrula, sahne_kaydet ile yaz. Alan bicimi: rehber(konu=\"sahne\")."}
    if yontem == "ping":
        return {}
    if yontem == "tools/list":
        return {"tools": [t for _, t in ARACLAR.values()]}
    if yontem == "tools/call":
        ad, a = p.get("name"), p.get("arguments") or {}
        if ad not in ARACLAR:
            raise RpcHatasi(-32602, f"bilinmeyen arac: {ad}")
        if not isinstance(a, dict):
            raise RpcHatasi(-32602, "arguments bir nesne olmali")
        return cagir(ad, a)
    raise RpcHatasi(-32601, f"bilinmeyen yontem: {yontem}")


def kapat():
    if _gecici:          # ortak oturum arayuz.py'nindir, kapatilmaz
        try:
            O.bitir()
        except Exception:
            O.oldur()
        shutil.rmtree(_gecici, ignore_errors=True)


def main():
    import signal
    atexit.register(kapat)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))   # istemci sunucuyu kapatinca editor arkada kalmasin
    gir, cik = sys.stdin.buffer, sys.stdout.buffer

    def yaz(ileti):
        cik.write(json.dumps(ileti, ensure_ascii=False).encode("utf-8", "replace") + b"\n")
        cik.flush()

    for ham in gir:
        if not ham.strip():
            continue
        try:
            m = json.loads(ham)
        except ValueError:
            yaz({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "gecersiz JSON"}})
            continue
        if not isinstance(m, dict) or not isinstance(m.get("method"), str):
            if isinstance(m, dict) and ("result" in m or "error" in m):
                continue
            yaz({"jsonrpc": "2.0", "id": m.get("id") if isinstance(m, dict) else None, "error": {"code": -32600, "message": "gecersiz istek"}})
            continue
        if "id" not in m:
            continue     # bildirim (notifications/...): yanitlanmaz
        y = {"jsonrpc": "2.0", "id": m["id"]}
        try:
            p = m.get("params") or {}
            y["result"] = isle(m["method"], p if isinstance(p, dict) else {})
        except RpcHatasi as e:
            y["error"] = {"code": e.kod, "message": str(e)}
        except Exception as e:     # sunucu tek bir arac yuzunden dusmesin
            y["error"] = {"code": -32603, "message": f"{type(e).__name__}: {e}"}
        yaz(y)
    return 0


if __name__ == "__main__":
    sys.exit(main())
