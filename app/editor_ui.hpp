// L6 APP — Editor arayuzu: Dear ImGui (vendored, MIT) + ImGuizmo, motorun
// Vulkan cihazi/gecisi uzerinde. Yalniz MASAUSTU editor icin; oyun ici HUD
// kendi 2B cekirdegimizde kalir (0 ayirma, telefon). ImGui malloc kullanir
// (AllocGate 'new' saymaz); editor karesi 0-ayirma kapisinin disindadir.
// Vulkan fonksiyonlari bizim dlopen'li yukleyiciden (LoadFunctions), prototip yok.
#pragma once
#include <cstdint>

#include "app/editor_files.hpp" // FileEntry — betik tarayicisinin kaziyici tamponu
#include "content/scene.hpp"
#include "platform/window.hpp"
#include "renderer/renderer.hpp"
#include "rhi/device.hpp"

namespace tulpar::engine::app {

struct EditorUiStats {
  uint32_t vertices = 0, indices = 0, draw_lists = 0;
};

// Tulpar Koyu temasini gecerli ImGui baglamina uygular: TEK palet (editor_ui.cpp
// icindeki isimli sabitler) tum ImGuiCol_* girdilerini besler, olculer scale ile
// carpilir (ImGuiStyle::ScaleAllSizes). IDEMPOTENT: stil her cagrida sifirdan
// kurulur, bu yuzden tekrar tekrar cagirmak olculeri BUYUTMEZ.
//   scale       : 1.0 = 96 dpi. Kenar yuvarlaklig/bosluk/yazi birlikte olceklenir.
//   srgb_target : hedef ek *_SRGB formatinda mi. ImGui sRGB'den habersizdir; renk
//                 dogrudan yazilir ve donanim onu DOGRUSAL sanip kodlar. true ise
//                 palet sRGB -> dogrusal cevrilir, boylece ekranda yazilan altigen
//                 degerin ta kendisi cikar (kontrol: false, gozle acik/yikanmis).
// ImGui'nin KURTARILABILIR kullanici hatasi sayaci (dengesiz Begin/End vb.).
// ImGui bunlari basip devam eder; basmak kapi degildir, bu yuzden sayiliyor.
// Penceresiz kosum ve tests/test_editor_imgui.cpp SIFIR bekler.
uint32_t editor_ui_imgui_errors();
void editor_ui_reset_imgui_errors();

void editor_apply_theme(float scale, bool srgb_target);

// --- Palet DISA ACIK ---------------------------------------------------------
// Editorun uc arayuz katmani (cerceve: menu/arac/durum cubugu, ozellik
// widget'lari, viewport kaplamasi) AYNI paletten beslensin diye. Renk, stilin
// RENK UZAYINDADIR: editor_apply_theme(srgb_target=true) sonrasi dogrusaldir ve
// dogrudan ImGui::PushStyleColor / ImDrawList'e verilir, bir daha CEVRILMEZ.
// Tema uygulanmadan once (baglam yokken) ham sRGB doner.
enum class Tone : uint8_t {
  Bg0, Bg1, Bg2, Bg3, Bg4, Line, Text, TextDim, Accent, AccentHi, AccentLo, Warn, White,
  AxisX, AxisY, AxisZ, // vec3 rozetleri + eksen gostergesi: kirmizi/yesil/mavi (Unity/Blender gelenegi)
  Ok, Err,             // durum noktalari: yuklendi / yuklenemedi
  Input,               // COKUK yuzey: girdi kutusu zemini (panelden KOYU)
  TextMute,            // pasif metin, yer tutucu (TextDim'den de soluk)
  Select,              // liste/agac secim seridi (doygun DEGIL)
  Count
};
// out[4] = r,g,b,a (0..1). Gecersiz t: Text.
void editor_tone(Tone t, float out[4]);
// U11 C6: tema (0 koyu, 1 acik). Ayarlamak etkin paleti degistirir; ImGui stili icin editor_apply_theme yeniden
// cagrilmali (EditorUi::set_ui_scale yapar). editor_tema_tonu: istenen temanin HAM sRGB tonu (karsitlik testi).
void editor_tema_ayarla(int tema);
// Renkli zemin (eksen diski, vurgu dugmesi, renk ornegi) uzerindeki KOYU murekkep: temadan bagimsiz (Bg0 acik temada
// acik gri olur). Koyu paletin bg0'i, tema donusumuyle (sRGB hedefte dogrusal) — koyu temada eski Bg0 ile bayt ayni.
uint32_t editor_koyu_murekkep(float alfa = 1.0f);
int editor_tema();
void editor_tema_tonu(int tema, Tone t, float out[4]);

// --- Tipografi olcegi --------------------------------------------------------
// Tek font yuzu, UC boyut kademesi. Vendored ImGui 1.92 dinamik boyut
// destekledigi icin (PushFont(NULL, px)) ikinci bir TTF gerekmiyor.
// AGIRLIK yok; hiyerarsi boyut + renk kademesi + BUYUK HARF ile kurulur
// (bkz. docs/engine/EDITOR-TASARIM.md §4).
enum class TextSize : uint8_t {
  Sm, // 11/13 — durum cubugu, sutun basligi, ust veri, rozet
  Md, // taban — etiket, deger, menu, dugme
  Lg, // 15/13 — panel basligi, secili nesne adi
};
// Push/pop CIFTLER halinde cagrilir. Baglam yoksa ikisi de sessizce doner.
void push_text_size(TextSize s);
void pop_text_size();

// Metni max_w piksele sigacak sekilde "…" ile kirpar (UTF-8 sinirinda keser).
// ImGui baglami gerekir (CalcTextSize). Sigiyorsa oldugu gibi kopyalar. out her
// zaman NUL ile biter. Donus: yazilan uzunluk (bayt).
uint32_t editor_ellipsize(const char *s, float max_w, char *out, uint32_t cap);
// U11 C3: editor_ellipsize GERCEKTEN kirptiginda cagrilir (orijinal metin). UX olcumu kurar (editor_ux); null: bedelsiz.
extern void (*g_editor_kisaltma_kanca)(const char *orijinal);

// --- Basit / Gelismis kip (docs/EDITOR-UYGULAMA-PLANI.md U5) ----------------------------------
// Basit (varsayilan, oyun yapan icin): teknik olcumler (SetPass, arena, tick, ucgen/piksel...),
// gorunum kipleri ve deneysel menuler gizli; Stats kisa. Gelismis: bugunku ekranin TAMAMI.
// Tek kaynak bu bayrak; tercih kullanici ayar dizininde ("kip" dosyasi).
bool editor_gelismis();
void editor_gelismis_ayarla(bool gelismis);

class EditorUi {
public:
  // rp/subpass: ImGui'nin cizecegi gecis (renk subpass'i). image_count: swapchain
  // goruntu sayisi (>= 2). font_ttf: varsa TrueType (Turkce glifler), yoksa gomulu.
  // ui_scale: DPI / kullanici olcegi (bkz. set_ui_scale). srgb_target: bkz.
  // editor_apply_theme. Eski dort-argumanli cagrilar degismeden derlenir.
  // icon_ttf: metin fontunun atlasina BIRLESTIRILECEK ikon fontu (Material
  // Icons). null/bulunamadi: sessizce atlanir, arayuz calisir ama ikon
  // yerine eksik-glif kutusu cizilir. Neden gerekli: DejaVuSans bir METIN
  // fontudur ve editorun kullandigi sembollerin bir kismini (kamera, ses,
  // betik, istatistik... olculdu: 16 kod noktasi, 34 cagri) ICERMEZ.
  bool init(rhi::Device &dev, VkRenderPass rp, uint32_t subpass, uint32_t image_count, const char *font_ttf, float font_px,
            float ui_scale = 1.0f, bool srgb_target = true, const char *icon_ttf = nullptr);
  void shutdown();
  // Ikon fontu atlasa birlestirildi mi. false ise ICON_MD_* glifleri
  // eksik-glif kutusu olarak cizilir (font dosyasi bulunamadi).
  bool icons_ok() const { return icons_ok_; }
  // Kare: girdi (null = headless, girdi yok), gorunen olcu (GORUNTU piksel), dt.
  void begin_frame(const platform::InputState *in, float width, float height, float dt);
  void end_frame(); // ImGui::Render
  void record(VkCommandBuffer cb); // renk subpass'i icinde, 3B ve HUD'dan sonra
  EditorUiStats stats() const { return stats_; }
  bool ok() const { return ok_; }
  const char *last_error() const { return err_; }
  // Arayuz olcegi (DPI ya da kullanici tercihi): stil olculeri + yazi boyutu.
  // Kare icinde de degistirilebilir (1.92 yazi tipini yeniden pisirir). Gecerli
  // bir deger 0.5..4 arasina KIRPILIR; gecersiz bir deger (<= 0, NaN) ise sessizce
  // kirpilmaz, VARSAYILANA (1.0) doner — sifirlanmis bir alan arayuzu okunmaz
  // kucukluge dusurmesin. Kaynak disaridadir: pencere sistemi contents-scale'i,
  // ayar dosyasi ya da menudeki bir kaydirac.
  void set_ui_scale(float s);
  float ui_scale() const { return ui_scale_; }
  // Isaretci olcegi: girdi MANTIKSAL pikselde gelirken (glfwGetCursorPos) gorunen
  // olcu CERCEVE TAMPONU pikselinde ise (HiDPI'da ikisi ayni degildir) fare konumu
  // bununla carpilir. 1.0 = ayni olcek. Yanlis birakilirsa fare arayuzun yaninda
  // durur: tiklamalar ISKALAR ve wants_mouse() yanlis cevap verir.
  void set_pointer_scale(float s);
  float pointer_scale() const { return pointer_scale_; }
  // Fare ImGui pencerelerinin uzerinde mi (sahne kamerasi o zaman girdi almaz).
  // ImGui suruklemenin NEREDE basladigini kendi izler (io.MouseDownOwned): 3B'de
  // baslayan surukleme pencerenin uzerinden gecse de yakalanmaz, tersi de boyle
  // — kosul her iki uca da dogru cevap verir, yeter ki tus olaylari beslensin.
  bool wants_mouse() const;
  // ImGui bir ogeyi etkin tutuyor mu (metin kutusu, kaydirac surukleme) ya da
  // kipli pencere acik mi. Klavye gezinmesi ACIK olsa bile bu bayrak SADECE
  // bunlarla true olur (io.ConfigNavCaptureKeyboard = false): yoksa odakli bir
  // pencere varken surekli true kalir ve editorun ham tus kisayollari (T/R/S) olur.
  bool wants_keyboard() const;
  // Su an METIN yaziliyor mu. Ham harf kisayollari icin dogru kosul budur;
  // wants_keyboard() daha genistir (kaydirac suruklerken de true).
  bool wants_text_input() const;

private:
  void push_input(const platform::InputState *in);

  rhi::Device *dev_ = nullptr;
  bool ok_ = false;
  bool prev_keys_[512] = {};
  bool prev_mouse_[3] = {};
  double prev_scroll_ = 0;
  float ui_scale_ = 1.0f;
  float pointer_scale_ = 1.0f;
  float font_px_ = 0;
  bool srgb_target_ = true;
  bool icons_ok_ = false; // ikon fontu atlasa girdi mi (kapilar bunu sorar)
  EditorUiStats stats_{};
  char err_[128] = {0};
};


// --- Editor mantigi (ImGui'siz) ---------------------------------------------
// Secim kumesi, islem gruplari, kaynak tarayici ve tel gizmo cizimi burada
// yasar; editor paneli (editor_app.cpp) yalniz bunlari cagirir. Neden bu
// dosyada: engine_tests app/ icinden yalniz bu TU'yu derler, kapilar boylece
// editorun CALISTIRDIGI kodu olcer (ikinci bir kopya degil).

// Coklu secim: items[0] = ana secili (gizmo ona bagli), kalani grup.
struct Selection {
  static constexpr uint32_t kMax = content::kSceneMaxEntities;
  int32_t items[kMax] = {};
  uint32_t count = 0;
  int32_t primary() const { return count ? items[0] : -1; }
  bool contains(int32_t i) const;
  void clear() { count = 0; }
  void set_single(int32_t i);               // i < 0: temizler
  bool toggle(int32_t i);                   // Ctrl+tik: ekle/cikar; donus = eklendi mi
  void erase(int32_t i);
  void after_remove(int32_t removed);       // varlik silindi: indeksleri kaydir
  uint32_t sorted_desc(int32_t *out) const; // grup silme sirasi (buyukten kucuge)
};

// Bir kullanici eylemi gunlukte N ardisik islem olabilir (grup tasima = N
// set_entity, grup silme = N remove_entity). content::SceneHistory islem
// basina calisir; grup sinirlari burada tutulur, geri al/yinele grubu birlikte
// isler. Bilinmeyen sinir (tasma / temizlenmis) = 1 islem: hicbir zaman
// gunlukten fazlasini tuketmez, cagiran undo donusune bakar.
class OpGroups {
public:
  void push(uint32_t n); // n islem = tek eylem (n == 0 yok sayilir)
  uint32_t undo_size();
  uint32_t redo_size();
  void clear() { count_ = cursor_ = 0; }
  // SceneHistory::drop_oldest ile ayni adim: yinele kuyrugu varsa onu, yoksa en eski grubun bir islemini dusurur.
  void drop_oldest_op();
  uint32_t depth() const { return cursor_; }
  // Salt okunur (gecmis paneli): undo_size()/redo_size() imleci OYNATIR, bunlar oynatmaz.
  uint32_t count() const { return count_; }
  uint32_t cursor() const { return cursor_; }
  uint32_t size_at(uint32_t i) const { return i < count_ ? sizes_[i] : 0; }

private:
  static constexpr uint32_t kCap = 256;
  uint32_t sizes_[kCap] = {};
  uint32_t count_ = 0, cursor_ = 0;
};

// Kaynak tarayici: sahne dosyasinin dizinindeki glTF dosyalari (POSIX dirent).
// Tarayici listesi artik IKI tur tasiyor. Tur bir bayrak degil ENUM, cunku
// davranis her yerde ayrisiyor: modeller sahneye eklenir, betikler secili
// varliga ATANIR; surukleme yukleri bile farkli ("ASSET_FILE" / "SCRIPT_FILE").
enum class AssetKind : uint8_t { Model, Script, Animator };   // Animator: .animator (A3); cift tik Kod panelinde acar
struct AssetFile {
  char name[content::kScenePathLen] = {0};
  bool in_scene = false; // sahnenin kaynak tablosunda kayitli mi
  int32_t index = -1;    // kayitliysa kaynak indeksi
  AssetKind kind = AssetKind::Model;
};
// dir icindeki *.gltf / *.glb dosyalari, ada gore sirali (belirlenimli: readdir
// sirasi dosya sistemine bagli). Donus: bulunan sayi (cap ile sinirli).
uint32_t editor_scan_assets(const char *dir, const content::SceneDesc &d, AssetFile *out, uint32_t cap);

// --- Malzeme dokulari (H4) -------------------------------------------------
// Doku olarak baglanabilecek proje goruntuleri: sahne dizini ve onun `dokular/` alt dizini (PNG/JPG), sahne dizinine GORELI
// ("tas.png", "dokular/dama.png"). Sahne dizini blogu once, dokular/ blogu sonra; her blok ada gore sirali (belirlenimli).
uint32_t editor_scan_images(const char *scene_dir, char (*out)[content::kScenePathLen], uint32_t cap);
// Varligin doku yuvasina (content::kMatTex*) `rel`i baglar; rel nullptr/"" = yuvayi bosalt. Doku tabloda yoksa GUNLUGE eklenir
// (SceneHistory::add_texture, geri alinabilir), sonra varlik set_entity ile guncellenir. Donus: gunluge yazilan islem sayisi
// (cagiran tek grup yapar); 0 = degisiklik yok ya da tablo dolu (out_full).
uint32_t editor_set_entity_texture(content::SceneDesc &d, content::SceneHistory &h, uint32_t ent, uint32_t slot, const char *rel,
                                   bool *out_full = nullptr);
// Editorun deneme dokusunu (RGBA8) projeye PNG yazar: `<scene_dir>/<rel>`. Dosya ZATEN VARSA dokunmaz (kullanici duzenlemis
// olabilir) ve true doner. Oyun yalniz bu dosyayi bilir: deneme dokusu secmek = projeye gercek bir goruntu koymak.
bool editor_write_sample_texture(const char *scene_dir, const char *rel, const uint8_t *rgba, uint32_t w, uint32_t h, char *err,
                                 uint32_t err_cap);

// --- Tulpar betikleri (.tpr) ------------------------------------------------
// AYRI fonksiyon, editor_scan_assets'i genisletmek DEGIL. Iki sebep:
//   * O tarayici `.gltf`/`.glb` sozlesmesiyle kapili (tests/test_editor.cpp
//     `only_gltf` kontrolu tam bunu olcuyor) ve headless kaynak tarayici
//     kapisi (editor_app.cpp) `browse[0]`in bir MODEL oldugunu varsayiyor.
//   * Betik taramasi IKI kokten ve OZYINELEMELI; modeller tek dizin, tek
//     katman. Ayni fonksiyona iki farkli sozlesme sigmaz.
//
// Kokler: sahne dosyasinin dizini (oyunun kendi betikleri) ve deponun
// `tulpar/` agaci (ornekler + engine.tpr). Olculdu 2026-09-22: depodaki bes
// .tpr'nin dordu `tulpar/` altinda, yani tek kok yetmiyor.
//
// Cikti `char[][kScenePathLen]`, AssetFile DEGIL: denetci secicisi
// (editor_widgets.hpp `prop_asset`) tam bu tipi istiyor, araya bir esleme
// tablosu koymamak icin.
struct ScriptScanResult {
  uint32_t count = 0;      // out'a yazilan betik
  uint32_t truncated = 0;  // cap'e ya da ad tavanina sigmayan
  uint32_t clipped = 0;    // derinlik/kuyruk tavani yuzunden inilmeyen dizin
  bool scene_ok = false;   // sahne dizini acilabildi mi
  bool tulpar_ok = false;  // tulpar/ koku acilabildi mi
  char err[192] = {0};     // ilk acilamayan kokun sebebi ("" = ikisi de acildi)
};
// Sahne dizini isabetleri o dizine GORELI saklanir; `tulpar/` isabetleri
// "tulpar/" onekiyle. Onek SART: iki kokte de `main.tpr` olabilir ve onun
// hangisi oldugu atamadan anlasilmali. Sahne blogu ONCE, tulpar/ blogu SONRA;
// her blok kendi icinde sirali (global siralama DEGIL — iki kok ayri kalsin).
//
// `scratch` cagirana ait: fonksiyon yigina buyuk tampon koymuyor.
ScriptScanResult editor_scan_scripts(const char *scene_dir, const char *tulpar_root,
                                     char (*out)[content::kScenePathLen], uint32_t cap,
                                     FileEntry *scratch, uint32_t scratch_cap);
// --- Yeni betik ------------------------------------------------------------
// Motor kancayi DOSYA ADINDAN kuruyor: "davranis/kovala.tpr" -> taban
// "kovala" -> `kovala_baslat`, `kovala_guncelle` ... (bridge/engine_api.cpp,
// script_base_name). Buradaki taban kurali ONUNLA AYNI: son '/' ya da '\\'
// sonrasi, ilk '.' oncesi. Farkli olsaydi editorun yazdigi iskelet
// derlenirdi ama motor fonksiyonu ASLA bulamazdi.
void editor_script_base(const char *path, char *out, uint32_t cap);
// Taban bir fonksiyon adi onekine donusebilir mi: ASCII harf/rakam/_,
// rakamla baslamaz. Tulpar'in lexer'i UTF-8 tanimlayiciya izin veriyor ama
// kanca `t_<ad>` sembolu olarak dlsym ile araniyor ve ASCII disi sembol
// adinin uc platformda da cozuldugu OLCULMEDI — o yuzden reddediliyor.
// `why` doluysa neden reddedildigini yazar.
bool editor_script_name_ok(const char *base, char *why, uint32_t why_cap);
// Mutlak yoldan atama etiketi — tarayicinin (editor_scan_scripts) kurali:
// sahne dizini altindaysa ona GORELI, tulpar/ altindaysa "tulpar/" onekli,
// ikisi de degilse mutlak yol aynen. Etiket listede ayni satiri gostersin.
bool editor_script_label(const char *abs_path, const char *scene_dir, const char *tulpar_root, char *out, uint32_t cap);
// Iskelet metni: dort kancanin imzasi, import hatirlaticisi, baslat +
// guncelle + bitir govdeleri. `import_path` bos olabilir (bilinmiyorsa).
// Donus: yazilan bayt; 0 = sigmadi.
uint32_t editor_script_skeleton(const char *base, const char *import_path, char *out, uint32_t cap);
// Etiketi diskteki dosyaya cevir — editor_script_label'in TERSI: "tulpar/"
// onekli -> tulpar_root altinda, mutlak -> aynen, digeri -> sahne dizinine
// goreli. Dosya VAR OLMASA da yolu yazar (cagiran "bulunamadi: <yol>" desin).
bool editor_script_resolve(const char *label, const char *scene_dir, const char *tulpar_root, char *out, uint32_t cap);
// Dosyayi kod editorunde ac, BEKLEMEDEN (editor kapansa da acik kalir).
// Sira: TULPAR_KOD_EDITORU (tek program adi/yolu, arguman ALMAZ — kabuk yok),
// sonra `code` (VS Code), sonra platformun varsayilani (Linux xdg-open,
// macOS `open -t`, Windows notepad). $EDITOR BILEREK kullanilmiyor: genelde
// vim/nano gibi terminal editorudur ve terminalsiz baslatilinca bos kalir.
// `used` hangi programin acildigini yazar; basarisizsa `err` denenenleri.
bool editor_open_in_code_editor(const char *path, char *used, uint32_t used_cap, char *err, uint32_t err_cap);
// Satira atlayarak acar: TULPAR_KOD_EDITORU yoksa once VS Code/Codium `-g yol:satir`; olmazsa
// editor_open_in_code_editor (satirsiz). line == 0: dogrudan satirsiz yol.
bool editor_open_in_code_editor_at(const char *path, uint32_t line, char *used, uint32_t used_cap, char *err, uint32_t err_cap);
// Derleyici ciktisindaki ILK hata konumu (TulparLang bicimi "  --> oyun.tpr:57", satirdan sonra
// ":sutun" de olabilir). Yol Windows'ta "C:\\x\\oyun.tpr:57" gibi ':' icerir: satir SON ':'dan alinir.
// Bulursa true; dosya bos degil ve satir > 0.
bool betik_hata_konumu(const char *metin, char *dosya, uint32_t dosya_cap, uint32_t *satir);
// Yukaridakinin cekirdegi, aday listesi disaridan: kapi GERCEK bir kod
// editoru acmadan (CI'da ve gelistiricinin masasinda) sirayi olcebilsin.
struct CodeEditorCandidate {
  const char *prog;    // PATH'te aranir; bos/null atlanir
  const char *pre_arg; // dosyadan ONCE tek arguman (macOS `open -t`), null = yok
};
bool editor_open_with_candidates(const char *path, const CodeEditorCandidate *c, uint32_t n, char *used, uint32_t used_cap, char *err,
                                 uint32_t err_cap);
// Dosyayi yaz. Var olan dosyanin UZERINE YAZMAZ (kullanicinin kodunu siler);
// ad gecersizse de yazmaz. `err` Turkce sebep.
bool editor_script_create(const char *abs_path, const char *import_path, char *err, uint32_t err_cap);

// Kaynagi sahneye ekler (varsa mevcut indeks) ve o kaynakla yeni bir varlik
// kurar (kSceneModel). YENI kaynak da gunluge girer (SceneHistory::add_asset):
// geri al once varligi, sonra kaynak satirini kaldirir — sahne bayt bayt
// eklemeden onceki hale doner. (Eskiden tablo append-only idi ve geri almadan
// sonra kimsenin kullanmadigi bir `kaynak` satiri kaliyordu.) Donus: gunluge
// giren islem sayisi — yeni kaynakla 2, mevcut kaynakla 1, eklenemediyse 0 —
// cagiran onu TEK grup olarak iter; out_asset = kaynak indeksi.
uint32_t editor_add_asset_entity(content::SceneDesc &d, content::SceneHistory &h, const char *file, Vec3 pos, int32_t *out_asset);
// "Kaynak eklenemedi" nedeni (M1): kaynak tablosu dolu (kSceneMaxAssets = 64), varlik tavani (256) ya da bilinmeyen; out'a okunur Turkce metin.
void editor_add_asset_neden(const content::SceneDesc &d, const char *file, char *out, uint32_t cap);
// Yeni ilkelin oturacagi yukseklik: (x,z) noktasinin ALTINDAKI en yuksek kutu ust yuzu (kok
// seviyesindeki, donmemis kutu ilkelleri — arena zemini/duvarlari, platformlar). `tavan` ustundeki
// yuzeyler sayilmaz (kameranin baktigi noktanin cok ustundeki bir tavana tirmanmasin). Yoksa
// `varsayilan`. Eskiden yeni kup kameranin hedefine (zeminin TAM yuzeyine) merkezden konuyordu:
// yarisi zemine gomuluydu (2026-11-10 arayuz surucusu degerlendirmesi).
// Gunun saati (0..24, ondalik) -> "SS:DD" (DragFloat bicimi olarak; icinde '%' yok). 14.5 -> "14:30".
void editor_saat_bicimi(float saat, char *out, uint32_t cap);
float editor_zemin_ustu(const content::SceneDesc &d, float x, float z, float tavan, float varsayilan);

// Surukleme bitince grubu gunluge yazar: once hepsi 'before'a dondurulur, sonra
// SceneHistory once/sonra kaydeder (her varlik bir islem). Donus: islem sayisi.
uint32_t selection_commit(content::SceneDesc &d, content::SceneHistory &h, const int32_t *sel, uint32_t n,
                          const content::SceneEntity *before, const content::SceneEntity *after);
// Grup tasima: secili varliklarin tamamini delta kadar oteler, tek grup.
uint32_t selection_translate(content::SceneDesc &d, content::SceneHistory &h, const int32_t *sel, uint32_t n, Vec3 delta);
// Grup silme: buyukten kucuge (indeksler kaymasin). Donus: islem sayisi.
uint32_t selection_remove(content::SceneDesc &d, content::SceneHistory &h, const int32_t *sel, uint32_t n);

// Isik/golge gizmolari: AYRI BIR CIZGI BORU HATTI YOK — motorun kendi draw'u
// ile ince kutulardan tel cerceve (birim kup mesh'i, +-0.5).
struct GizmoOptions {
  bool light_radius = true;    // isik varliklarinin yaricapi (tel kutu)
  bool light_glyph = true;     // isik varligini isaretleyen yildiz/isin sekli (kup DEGIL)
  bool shadow_volume = true;   // Dunya panelindeki golge hacmi (tel kutu)
  bool sun_dir = true;         // gunes yonu (ok; isiga dogru)
  bool camera_frustum = true;  // kamera varliklarinin govdesi + gorus alani (tel kafes)
  bool env_volumes = true;     // cevre hacimleri: yansima sondasi (IBL) + yanki alani (Reverb)
  float thickness = 0.06f;     // tel kalinligi (dunya birimi)
  // Kamera konumu verilirse isik isaretleri UZAKLIGA gore olceklenir (ekranda ~sabit boy; 10 m'de 1x,
  // 0.04x..2x). Verilmezse eski sabit dunya boyu. Gercek olcekli kucuk sahnede (bilardo masasi,
  // 2026-11-10) 0.7 m'lik yildiz + 2.6 m'lik yaricap kutusu lambanin etrafinda "direk" gibi gorunuyordu.
  bool scale_by_camera = false;
  Vec3 camera_eye{0, 0, 0};
  // true: isik yaricapi kutusu yalniz SECILI isikta (Unity'nin menzil kuresi gibi). Basit kip.
  bool light_radius_selected_only = false;
};
// Donus: yapilan ren.draw cagrisi sayisi (secili isik daha parlak cizilir).
// Gorunum kipleri (Carpisma / Sinirlar) icin tel kutular. _m: yerel yarim
// olcu + dunya matrisi (govdeyle doner); _aabb: eksen hizali dunya kutusu.
uint32_t editor_wire_box_m(renderer::Renderer &ren, renderer::MeshHandle cube, const Mat4 &m, Vec3 half, Vec3 color,
                           float th);
uint32_t editor_wire_aabb(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 lo, Vec3 hi, Vec3 color, float th);
// SECIM isareti: kutunun 8 kosesinde 3'er kisa cizgi (Godot gibi koseli parantez). Kenar boyunun `oran`i
// kadar (en cok 0.5). Eskiden secili varlik SARIYA boyanarak cizilirdi: kendi rengi hic gorunmuyordu,
// secili iken renk degistirmek fark edilmiyordu (kullanici, 2026-11-11). Donus: cizim sayisi (24).
uint32_t editor_select_corners(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 lo, Vec3 hi, Vec3 color, float th, float oran);
// Yukaridakinin geometrisi (GPU'suz olculsun): a[i]->b[i] 24 parca. Donus 24.
uint32_t editor_select_corner_segments(Vec3 lo, Vec3 hi, float oran, Vec3 *a, Vec3 *b);
uint32_t editor_draw_gizmos(renderer::Renderer &ren, renderer::MeshHandle cube, const content::SceneDesc &d, const int32_t *sel,
                            uint32_t n, const GizmoOptions &o);

} // namespace tulpar::engine::app
