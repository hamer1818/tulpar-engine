#!/usr/bin/env python3
"""Yapay zeka araclarinin baslaticisi: motoru bulur, bu projeyi tanitir, isi motorun araclarina devreder.

  tools/yapay_zeka.py                    MCP sunucusu (.mcp.json bunu calistirir)
  tools/yapay_zeka.py baslat             penceresiz editoru bu projenin sahnesiyle acar
  tools/yapay_zeka.py varliklar          sonraki her komut o editore gider (tam liste: yardim)
  tools/yapay_zeka.py bitir

Motor: $TULPAR_ENGINE_DIR, yoksa .motor baglantisi (editor kurar; tools/ortam.sh yeniler).
"""
import hashlib
import os
import runpy
import sys
import tempfile

PROJE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def araclar():
    """Motorun tools/ dizini: kurulu editorde motorun icinde, kaynak agacinda .motor (= yapi/) dizininin yaninda."""
    bakilan = []
    for d in (os.environ.get("TULPAR_ENGINE_DIR"), os.path.join(PROJE, ".motor")):
        if not d or not os.path.isdir(d):
            continue
        d = os.path.realpath(d)
        for k in (d, os.path.dirname(d)):
            t = os.path.join(k, "tools")
            if os.path.isfile(os.path.join(t, "mcp_sunucu.py")):
                return t
        bakilan.append(d)
    if bakilan:
        sys.exit(f"HATA: motorda yapay zeka araclari yok ({', '.join(bakilan)}): Tulpar Editor'u guncelleyin.")
    sys.exit("HATA: motor bulunamadi (.motor yok ya da kopuk). Projeyi Tulpar Editor'de acip bir kez F5'e basin "
             "ya da: TULPAR_ENGINE_DIR=<editorun dizini> tools/ortam.sh")


def main():
    for a in (sys.stdout, sys.stderr):   # Windows: yoldaki Turkce harf cp1252'de yazilamaz
        a.reconfigure(encoding="utf-8", errors="replace")
    t = araclar()
    sys.dont_write_bytecode = True       # motorun kurulu dizinine dosya birakma
    os.environ["TULPAR_PROJE"] = PROJE
    os.chdir(PROJE)
    betik = "arayuz.py" if len(sys.argv) > 1 else "mcp_sunucu.py"
    if betik == "arayuz.py":             # iki projenin kabuk oturumu birbirinin editorunu kapatmasin
        ad = "tulpar_arayuz_" + hashlib.sha1(PROJE.encode("utf-8", "replace")).hexdigest()[:10]
        os.environ.setdefault("TULPAR_ARAYUZ_DIZIN", os.path.join(tempfile.gettempdir(), ad))
    sys.argv[0] = os.path.join(t, betik)
    runpy.run_path(sys.argv[0], run_name="__main__")


if __name__ == "__main__":
    main()
