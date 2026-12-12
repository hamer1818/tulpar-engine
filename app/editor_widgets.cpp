// L6 APP — editor_widgets: bkz. editor_widgets.hpp.
//
// Tasarim ilkeleri (Unity Inspector / Godot Inspector / Unreal Details):
//  * Etiket solda, soluk; deger sagda, tam genislik. Hizalama tablo ile.
//  * Bilesik widget'lar (vec3, renk secici) PropItem'i alt ogelerinden
//    TOPLAR — geri alma "son oge"ye degil, bu toplama bakar.
//  * Renk yalniz editor_tone / ImGuiCol_*; olculer temanin FramePadding /
//    ItemInnerSpacing'inden turetilir ki UI olcegi (DPI) ile birlikte buyusun.
//  * Sinirli genislige giren her yazi editor_ellipsize'dan gecer; kirpilan
//    yazinin tamami ipucunda gorunur (sessiz kesme yok).
#include "app/editor_widgets.hpp"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <imgui.h>
#include <IconsMaterialDesign.h> // ikon makrolari (IconFontCppHeaders, Zlib)
#include <imgui_internal.h> // ClearActiveID (arama kutusu temizlenince metin durumu da sifirlansin)

namespace tulpar::engine::app {
namespace {

ImVec4 tone(Tone t, float alpha_mul = 1.0f) {
  float c[4];
  editor_tone(t, c);
  return ImVec4(c[0], c[1], c[2], c[3] * alpha_mul);
}
ImU32 tone_u32(Tone t, float alpha_mul = 1.0f) { return ImGui::GetColorU32(tone(t, alpha_mul)); }

WidgetRect item_rect() {
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  return WidgetRect{a.x, a.y, b.x, b.y};
}

const char *g_help = nullptr; // prop_help: bir sonraki satir tuketir
// Tek atimlik satir durumu (prop_label tuketir; satir suzgecle gizlenirse
// prop_row_skip SIFIRLAR — yoksa bir sonraki, ilgisiz satira sizardi).
Tone g_label_tone = Tone::TextDim;  // prop_label_tone
float g_trailing_w = 0.0f;          // prop_reserve_trailing: bir sonraki satir
float g_row_trailing = 0.0f;        // CIZILEN satirin ayrilmis sag payi
float g_row_right = 0.0f;           // cizilen satirin deger hucresinin sag kenari (ekran)
bool g_row_drawn = false;           // son prop_* satir cizdi mi
// U11 C3: onay kutusu satiri: etiket kendi sutununa sigmazsa deger sutununa TASABILIR (kutu sagda). prop_check
// kurar, prop_label tuketir. g_label_tasti: bu satirda tasti (kutu saga yaslanmali).
float g_label_kutu = 0.0f;
bool g_label_tasti = false;
// U11 C3: UYARLANIR etiket sutunu. Her prop tablosu onceki karede en uzun (sigmasi gereken) etiketin istedigi
// genisligi hatirlar; sutun o kadar acilir (panelin %45'ine kadar). 1280x720'de ~78 px'lik sutun "Huzme Yogunlugu",
// "Albedo Dokusu", "Normal Haritasi" etiketlerini kesiyordu (UX kisaltma olcumu, 2026-11-11). Sabit tablo, ayirma yok.
struct EtiketOlcu { ImGuiID id; int kare; float onceki, simdiki; };
EtiketOlcu g_etiket_olcu[64] = {};
int g_etiket_slot = -1;
WidgetRect g_trailing_rect;
WidgetRect g_slot_rect;
PropVec3Layout g_vec3_layout;
ComponentHeaderLayout g_hdr_layout;
HierarchyRowLayout g_row_layout;
HierarchyMenuLayout g_menu_layout;
WidgetRect g_last_prop;

// Son ImGui ogesinin etkinlik durumunu PropItem'e ekler (bilesik widget'lar
// her alt ogeden sonra cagirir) ve dikdortgenini kapilar icin birakir.
void accumulate(PropItem &it, bool changed) {
  it.changed |= changed;
  it.activated |= ImGui::IsItemActivated();
  it.deactivated |= ImGui::IsItemDeactivated();
  it.deactivated_after_edit |= ImGui::IsItemDeactivatedAfterEdit();
  g_last_prop = item_rect();
}

// Bir ozellik satiri: etiket hucresi (soluk, dikey ortali, kirpilmis) ve
// deger hucresine gecis (tam genislik). Kirpildiysa ya da yardim varsa ipucu.
void prop_label(const char *label) {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::AlignTextToFramePadding();
  // Sondaki ASCII parantez ("Pozlama (Exposure)", "Yayma Hizi (Spawn Rate)") GORUNEN etiketten dusulur,
  // ipucunda tam etiket kalir: ~130 px'lik sutunda Ingilizce ek Turkce adi "Karartma Guc..." diye
  // kesiyordu (arayuz surucusu, 2026-11-06). Turkce parantez ("(Giris)" / "(Genisleme)") KALIR: iki
  // satiri birbirinden ayiran odur. Arama (prop_row_visible) tam etiketle esler.
  char gorunen[96];
  std::snprintf(gorunen, sizeof gorunen, "%s", label);
  size_t gl = std::strlen(gorunen);
  if (gl > 3 && gorunen[gl - 1] == ')') {
    char *ac = nullptr;
    for (char *q = gorunen + gl - 1; q > gorunen + 1; q--)
      if (q[0] == '(' && q[-1] == ' ') { ac = q; break; }
    bool ascii = ac != nullptr;
    for (char *q = ac; ascii && *q; q++) if ((unsigned char)*q >= 0x80) ascii = false;
    if (ascii) ac[-1] = 0;
  }
  char buf[96];
  const float sutun = ImGui::GetContentRegionAvail().x;
  float genis = sutun;
  g_label_tasti = false;
  // U11 C3: onay kutusu satirinda etiket deger sutununa tasabilir (1280x720'de "Kamera gor…", "Cevre hacim…").
  if (g_label_kutu > 0.0f) {
    if (ImGuiTable *tb = ImGui::GetCurrentTable()) {
      const float sag = tb->Columns[tb->ColumnsCount - 1].WorkMaxX;
      const float g = sag - ImGui::GetCursorScreenPos().x - g_label_kutu - ImGui::GetStyle().ItemInnerSpacing.x * 2.0f;
      if (g > genis) genis = g;
    }
  }
  // Olcu: sigmasi GEREKEN etiket (onay kutusu satiri tasabildigi icin sayilmaz).
  if (g_label_kutu <= 0.0f && g_etiket_slot >= 0) {
    const float w = ImGui::CalcTextSize(gorunen).x;
    if (w > g_etiket_olcu[g_etiket_slot].simdiki) g_etiket_olcu[g_etiket_slot].simdiki = w;
  }
  editor_ellipsize(gorunen, genis, buf, sizeof buf);
  ImGui::PushStyleColor(ImGuiCol_Text, tone(g_label_tone));
  if (ImGui::CalcTextSize(buf).x > sutun + 0.5f) {
    // Sutun kirpmasinin disina: hucrenin cizim listesine genis kirpma ile. Fare alani yine etiket hucresi.
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float fh = ImGui::GetFrameHeight();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(p, ImVec2(p.x + genis, p.y + fh), false);
    dl->AddText(ImVec2(p.x, p.y + ImGui::GetStyle().FramePadding.y), ImGui::GetColorU32(ImGuiCol_Text), buf);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(sutun, ImGui::GetTextLineHeight()));
    g_label_tasti = true;
  } else {
    ImGui::TextUnformatted(buf);
  }
  ImGui::PopStyleColor();
  g_label_kutu = 0.0f;
  const bool cut = std::strcmp(buf, label) != 0;
  if ((cut || g_help) && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
    if (g_help) ImGui::SetTooltip("%s\n%s", label, g_help);
    else ImGui::SetTooltip("%s", label);
  }
  g_help = nullptr;
  g_label_tone = Tone::TextDim;
  ImGui::TableSetColumnIndex(1);
  g_row_right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  g_row_trailing = g_trailing_w > 0.0f ? g_trailing_w + ImGui::GetStyle().ItemInnerSpacing.x : 0.0f;
  g_trailing_w = 0.0f;
  g_row_drawn = true;
  ImGui::SetNextItemWidth(g_row_trailing > 0.0f ? -g_row_trailing : -FLT_MIN);
}
// Satir suzgecle gizlendi: tek atimlik durumlar bir sonraki satira SIZMASIN.
void prop_row_skip() {
  g_help = nullptr;
  g_label_tone = Tone::TextDim;
  g_trailing_w = 0.0f;
  g_row_trailing = 0.0f;
  g_row_drawn = false;
}

// Saydam zeminli, ustune gelince beliren kucuk simge dugmesi (baslik "✕",
// arama temizleme). Donus: basildi.
// on: etkin bir kipin dugmesi (nokta duzenleme ✥) — vurgu zemini ve parlak
// simge, ustune gelinmese de gorunur.
bool ghost_button(const char *label, float size, bool on = false) {
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushStyleColor(ImGuiCol_Button, on ? tone(Tone::AccentLo) : tone(Tone::Bg0, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? tone(Tone::Accent) : tone(Tone::Bg4));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, tone(Tone::AccentLo));
  ImGui::PushStyleColor(ImGuiCol_Text, on ? tone(Tone::AccentHi) : tone(Tone::TextDim));
  ImGui::PushStyleColor(ImGuiCol_Border, tone(Tone::Bg0, 0.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, s.FrameRounding * 0.75f);
  const bool pressed = ImGui::Button(label, ImVec2(size, size));
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(5);
  return pressed;
}

// Ortalanmis soluk ipucu: buyuk daire simgesi + sarilmis metin, alanin
// ust ucte birinde (Unity'nin "Nothing selected"i gibi).
void centered_hint(const char *hint) {
  const ImGuiStyle &s = ImGui::GetStyle();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float big = s.FontSizeBase * 2.2f;
  ImGui::PushFont(nullptr, big);
  const ImVec2 isz = ImGui::CalcTextSize("\xE2\x97\x8B"); // ○
  const float icon_h = ImGui::GetFontSize();
  ImGui::PopFont();
  const float wrap_w = avail.x > 40.0f ? avail.x - s.WindowPadding.x * 2.0f : avail.x;
  ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::TextDim));
  const ImVec2 tsz = ImGui::CalcTextSize(hint, nullptr, false, wrap_w);
  const float block_h = icon_h + s.ItemSpacing.y * 2.0f + tsz.y;
  float y = p.y + (avail.y - block_h) * 0.38f;
  if (y < p.y) y = p.y;
  ImGui::PushFont(nullptr, big);
  dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + (avail.x - isz.x) * 0.5f, y), tone_u32(Tone::Line), "\xE2\x97\x8B");
  ImGui::PopFont();
  y += icon_h + s.ItemSpacing.y * 2.0f;
  ImGui::SetCursorScreenPos(ImVec2(p.x + (avail.x - tsz.x) * 0.5f, y));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap_w);
  ImGui::TextUnformatted(hint);
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

// Turkce-duyarsiz katlama: ASCII kucuk harf; İ/ı -> i, Ğ/ğ -> g, Ş/ş -> s,
// Ö/ö -> o, Ü/ü -> u, Ç/ç -> c. Diger UTF-8 baytlari oldugu gibi gecer.
// Amac "Isik" yazana "isik"i de, "ISIK"i da bulmak — dilbilgisel dogruluk degil.
uint32_t fold(const char *s, char *out, uint32_t cap) {
  uint32_t n = 0;
  if (!s) { out[0] = 0; return 0; }
  const unsigned char *u = (const unsigned char *)s;
  while (*u && n + 1 < cap) {
    unsigned char c = *u;
    if (c < 0x80) {
      out[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
      u++;
      continue;
    }
    char rep = 0;
    if (c == 0xC4 && u[1]) {
      if (u[1] == 0xB0 || u[1] == 0xB1) rep = 'i';      // İ ı
      else if (u[1] == 0x9E || u[1] == 0x9F) rep = 'g'; // Ğ ğ
    } else if (c == 0xC5 && u[1]) {
      if (u[1] == 0x9E || u[1] == 0x9F) rep = 's';      // Ş ş
    } else if (c == 0xC3 && u[1]) {
      if (u[1] == 0x96 || u[1] == 0xB6) rep = 'o';      // Ö ö
      else if (u[1] == 0x9C || u[1] == 0xBC) rep = 'u'; // Ü ü
      else if (u[1] == 0x87 || u[1] == 0xA7) rep = 'c'; // Ç ç
    }
    if (rep) { out[n++] = rep; u += 2; continue; }
    out[n++] = (char)c;
    u++;
  }
  out[n] = 0;
  return n;
}

// Cizimle buyutec. Metin fontunda (DejaVuSans) U+2315 yok; ikon fontu
// birlestikten sonra ICON_MD_SEARCH da kullanilabilir ama bu cizim
// olceklenirken daha keskin duruyor ve ikon fontu yuklenemezse de calisir.
void draw_magnifier(ImDrawList *dl, ImVec2 c, float size, ImU32 col) {
  const float r = size * 0.30f;
  const float t = size > 14.0f ? 1.6f : 1.2f;
  dl->AddCircle(ImVec2(c.x - r * 0.35f, c.y - r * 0.35f), r, col, 0, t);
  const float d = r * 0.707f;
  dl->AddLine(ImVec2(c.x - r * 0.35f + d, c.y - r * 0.35f + d), ImVec2(c.x + r * 1.15f, c.y + r * 1.15f), col, t + 0.6f);
}

} // namespace

void akis_ayni_satir(const char *etiket) {
  ImGui::SameLine();
  const ImGuiStyle &sy = ImGui::GetStyle();
  const float w = ImGui::CalcTextSize(etiket, nullptr, true).x + sy.FramePadding.x * 2.0f;
  if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
}

// =============================================================================
// Ozellik tablosu
// =============================================================================

bool prop_begin(const char *id, float label_fraction) {
  if (!(label_fraction > 0.1f)) label_fraction = 0.30f; // NaN de buraya duser
  if (label_fraction > 0.8f) label_fraction = 0.8f;
  const ImGuiStyle &s = ImGui::GetStyle();
  const float avail = ImGui::GetContentRegionAvail().x;
  // Satir araligi: temanin CellPadding.y'si (3) + cerceve yuksekligi zaten
  // hava birakiyor; yatayda etiket ile deger arasina dar bir bosluk yeter.
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(s.CellPadding.x * 0.5f, s.CellPadding.y * 0.8f));
  const ImGuiTableFlags flags = ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_SizingFixedFit;
  if (!ImGui::BeginTable(id, 2, flags, ImVec2(-FLT_MIN, 0))) {
    ImGui::PopStyleVar();
    return false;
  }
  // Etiket sutunu UYARLANABILIR. Sabit oran (eski: 0.38) dar panelde deger
  // sutununu ACLIKTAN OLDURUYORDU: 250 px'lik bir panelde etiket 95 px
  // aliyor, kalan 155 px uc alana bolununce metne 26 px kaliyor ve "6.00"
  // KIRPILIYORDU (ekran goruntusunde "6.0(" olarak gorunen hata).
  // Alt sinir: en kisa etiket okunur kalsin. Ust sinir: genis panelde
  // etiket sutunu gereksiz yere buyuyup degerleri sага itmesin.
  // Etiket zaten sigmazsa "..." ile kirpiliyor ve ustune gelince tam adi
  // ipucunda gosteriliyor (bkz. prop_label), yani daraltmak bilgi kaybetmez.
  const float lo = std::floor(56.0f * (s.FramePadding.x / 6.0f)); // olcekle buyur
  const float hi = std::floor(160.0f * (s.FramePadding.x / 6.0f));
  float label_w = std::floor(avail * label_fraction);
  if (label_w < lo) label_w = lo;
  if (label_w > hi) label_w = hi;
  // U11 C3: onceki karede olculen en uzun etiket (dar panelde %45'e, genis panelde 200 px olcegine kadar).
  {
    const ImGuiID tid = ImGui::GetID(id);
    const int kare = ImGui::GetFrameCount();
    int bos = -1, yer = -1;
    for (int i = 0; i < 64; i++) {
      if (g_etiket_olcu[i].id == tid) { yer = i; break; }
      if (bos < 0 && (g_etiket_olcu[i].id == 0 || kare - g_etiket_olcu[i].kare > 600)) bos = i;
    }
    if (yer < 0 && bos >= 0) { g_etiket_olcu[bos] = EtiketOlcu{tid, kare, 0.0f, 0.0f}; yer = bos; }
    g_etiket_slot = yer;
    if (yer >= 0) {
      EtiketOlcu &e = g_etiket_olcu[yer];
      if (e.kare != kare) { e.onceki = e.simdiki; e.simdiki = 0.0f; e.kare = kare; }
      const float tavan = std::floor(std::fmin(avail * 0.50f, 200.0f * (s.FramePadding.x / 6.0f)));
      const float gerek = std::floor(e.onceki + s.CellPadding.x + 2.0f);
      if (gerek > label_w) label_w = gerek < tavan ? gerek : (tavan > label_w ? tavan : label_w);
    }
  }
  if (label_w > avail * 0.6f) label_w = std::floor(avail * 0.6f); // cok dar panel
  ImGui::TableSetupColumn("etiket", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, label_w);
  ImGui::TableSetupColumn("deger", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoResize);
  return true;
}

void prop_end() {
  g_etiket_slot = -1;
  ImGui::EndTable();
  ImGui::PopStyleVar();
}

void prop_help(const char *text) { g_help = text; }
void component_warning(const char *text) {
  if (!text) return;
  ImGui::PushTextWrapPos(0.0f); // dar Ozellikler panelinde (1280x720) kesilmesin, sarilsin
  ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::Warn));
  ImGui::TextWrapped(ICON_MD_WARNING "  %s", text);
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
}
void prop_label_tone(Tone t) { g_label_tone = t; }
void prop_reserve_trailing(float w) { g_trailing_w = w > 0.0f ? w : 0.0f; }
bool prop_row_drawn() { return g_row_drawn; }
bool prop_trailing_button(const char *icon, const char *tooltip) {
  const bool ready = g_row_drawn && g_row_trailing > 0.0f;
  const float w = g_row_trailing - ImGui::GetStyle().ItemInnerSpacing.x;
  g_trailing_w = 0.0f;
  g_row_trailing = 0.0f;
  if (!ready || !icon) return false;
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorScreenPos(ImVec2(g_row_right - w, ImGui::GetCursorScreenPos().y));
  const bool pressed = ghost_button(icon, w);
  g_trailing_rect = item_rect();
  if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tooltip);
  return pressed;
}
bool prop_trailing_slot(const char *icon, const char *tooltip, float w, bool on, bool disabled) {
  const float sp = ImGui::GetStyle().ItemInnerSpacing.x;
  const float avail = g_row_trailing - sp; // payin kalan genisligi (dugme alani)
  if (!g_row_drawn || w <= 0.0f || avail + 0.5f < w) return false;
  const float x = g_row_right - avail;      // kalan payin sol kenari
  g_row_trailing -= w;                      // sonraki dugme kalan paya
  if (!icon) return false;
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y));
  if (disabled) ImGui::BeginDisabled();
  const bool pressed = ghost_button(icon, w, on) && !disabled;
  if (disabled) ImGui::EndDisabled();
  g_slot_rect = item_rect();
  if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tooltip);
  return pressed;
}

// --- Ozellik aramasi ------------------------------------------------------
// UE5 Details panelinin arama kutusu: 40 alanli bir bilesende aradigini
// bulmanin tek yolu. Filtre bos degilse, etiketi eslesmeyen prop_* satiri
// HIC cizilmez ve bos PropItem doner (degisiklik yok = gunluge islem yok).
// Esleme hiyerarsi aramasiyla AYNI kuraldir (Turkce harf katlamali).
namespace {
const char *g_prop_filter = nullptr;
bool prop_visible(const char *label) { return !g_prop_filter || hierarchy_filter_match(label, g_prop_filter); }
bool prop_row_visible(const char *label) {
  if (prop_visible(label)) return true;
  prop_row_skip();
  return false;
}
} // namespace
void prop_set_filter(const char *filter) { g_prop_filter = (filter && *filter) ? filter : nullptr; }
bool prop_filter_active() { return g_prop_filter != nullptr; }

// U11 C2: GOSTERIMDE "-0.0" yok. Bicimin basamaginda sifira yuvarlanan deger (-0.0f, gizmodan kalan -0.00001)
// isaretsiz 0 gosterilir; VERI yalniz kullanici degistirirse yazilir (sessiz duzeltme yok).
float gosterim_sifirla(float v, const char *fmt) {
  int basamak = 3;
  if (fmt) {
    const char *n = std::strchr(fmt, '.');
    if (n && n[1] >= '0' && n[1] <= '9') basamak = n[1] - '0';
    else if (std::strstr(fmt, "%d") || std::strstr(fmt, "%.0")) basamak = 0;
  }
  float esik = 0.5f;
  for (int i = 0; i < basamak; i++) esik *= 0.1f;
  return std::fabs(v) < esik ? 0.0f : v;
}
namespace {
bool drag_float_temiz(const char *id, float *v, float speed, float min, float max, const char *fmt, ImGuiSliderFlags sf) {
  float g = gosterim_sifirla(*v, fmt);
  const bool ch = ImGui::DragFloat(id, &g, speed, min, max, fmt, sf);
  if (ch) *v = g;
  return ch;
}
} // namespace

PropItem prop_vec3(const char *label, float v[3], float speed, float min, float max, const char *fmt) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  const ImGuiStyle &s = ImGui::GetStyle();
  const float w = ImGui::GetContentRegionAvail().x - g_row_trailing; // ayrilmis sag pay (prop_reserve_trailing)
  const float h = ImGui::GetFrameHeight();
  static const char *const kAxis[3] = {"X", "Y", "Z"};
  static const Tone kTone[3] = {Tone::AxisX, Tone::AxisY, Tone::AxisZ};
  // Rozet: harf + iki yanda yarim FramePadding. Alanin sol kenarina BINER
  // (yuvarlak koseyi orter) — tek parca [X|0.000] kapsulu, arada bosluk yok.
  //
  // Rozet zemini eksenin renginde DEGIL, alanin kendi (cokuk) zemininde;
  // eksen rengi yalniz SOL KENARDAKI ince cubukta ve harfte gorunur. Dolu
  // renkli blok, satirda uc koyu doygun dikdortgen olusturup ozellik
  // panelini "oyuncak" gosteriyordu; sektor editorlerinde (UE5) eksen rengi
  // ince bir kenar isaretidir, yuzey degil.
  float badge_w = std::floor(ImGui::CalcTextSize("X").x + s.FramePadding.x);
  const float overlap = 2.0f; // Rozet, girdi kutusunun sol kenarini ortsun ama metin/eksi isaretini ASLA kapatmasin
  const float gap = s.ItemInnerSpacing.x;
  float field_w = std::floor((w - 3.0f * (badge_w - overlap) - 2.0f * gap) / 3.0f);
  // Alan, iki yandaki dolgudan SONRA en az "-000.00" kadar metin tasimali.
  // Tasiyamiyorsa rozetten HARFI dusurup yalniz eksen cubugunu birakiyoruz:
  // renk zaten hangi eksen oldugunu soyluyor, sayinin kirpilmasi ise bilgi
  // KAYBIDIR. Once metne yer acilir, en son caresi kirpmadir.
  const float need = ImGui::CalcTextSize("-000.00").x + s.FramePadding.x * 2.0f;
  bool letter = true;
  if (field_w < need) {
    const float bar_only = std::floor(s.FramePadding.x * 0.5f) + 2.0f;
    const float regained = (badge_w - bar_only) * 3.0f;
    if (std::floor((w - 3.0f * (bar_only - overlap) - 2.0f * gap) / 3.0f) >= need) {
      letter = false;
      badge_w = bar_only;
      field_w = std::floor((w - 3.0f * (badge_w - overlap) - 2.0f * gap) / 3.0f);
    }
    (void)regained;
  }
  // DIKEY YEDEK (EDITOR-UYGULAMA-PLANI U1, 2026-11-05): harfi dusurmek de yetmiyorsa (1280x720'de
  // Ozellikler paneli: alan 26 px, "-11.212" 57 px — U0 olcumu 16 kesik deger) uc eksen ALT ALTA
  // dizilir, her biri satirin tam genisliginde. Satir uc kat uzar ama SAYI KESILMEZ (kesik deger
  // bilgi kaybidir; yer ise kaydirmayla geri gelir).
  bool stacked = false;
  if (field_w < need) {
    stacked = true;
    letter = true;
    badge_w = std::floor(ImGui::CalcTextSize("X").x + s.FramePadding.x);
    field_w = std::floor(w - (badge_w - overlap));
  }
  if (field_w < badge_w) field_w = badge_w;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 p0 = p;
  const float row_step = h + s.ItemSpacing.y;
  const ImGuiSliderFlags sf = (min < max) ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
  for (int a = 0; a < 3; a++) {
    if (stacked) p = ImVec2(p0.x, p0.y + (float)a * row_step);
    const float fx = p.x + badge_w - overlap;
    ImGui::SetCursorScreenPos(ImVec2(fx, p.y));
    ImGui::SetNextItemWidth(field_w);
    ImGui::PushID(a);
    const bool ch = drag_float_temiz("##v", &v[a], speed, min, max, fmt, sf);
    ImGui::PopID();
    accumulate(it, ch);
    g_vec3_layout.field[a] = item_rect();
    // Rozet alandan SONRA cizilir ki alanin sol kosesini ortsun.
    const ImVec2 b0(p.x, p.y), b1(p.x + badge_w, p.y + h);
    dl->AddRectFilled(b0, b1, tone_u32(Tone::Input), s.FrameRounding, ImDrawFlags_RoundLeft);
    // Eksen cubugu: sol kenarda, cerceve yuksekliginin tamami boyunca.
    // Genislik FramePadding'e oranli (olcekle buyur), en az 3 piksel:
    // tests/test_editor_widgets.cpp rozeti `x0 + 2` pikselinden ornekliyor,
    // daha ince bir cubuk o ornegi kenar yumusatmasinin icine dusururdu.
    float bar_w = std::floor(s.FramePadding.x * 0.5f);
    if (bar_w < 3.0f) bar_w = 3.0f;
    dl->AddRectFilled(b0, ImVec2(b0.x + bar_w, b1.y), tone_u32(kTone[a]), s.FrameRounding,
                      ImDrawFlags_RoundLeft);
    if (letter) {
      const ImVec2 ts = ImGui::CalcTextSize(kAxis[a]);
      dl->AddText(ImVec2(std::floor(b0.x + bar_w + (badge_w - bar_w - ts.x) * 0.5f),
                         std::floor(b0.y + (h - ts.y) * 0.5f)),
                  tone_u32(kTone[a]), kAxis[a]);
    }
    g_vec3_layout.badge[a] = WidgetRect{b0.x, b0.y, b1.x, b1.y};
    p.x = fx + field_w + gap;
  }
  if (stacked) {
    // Imleci uc satirin altina tasi (tablo satiri yuksekligi buna gore buyur).
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + 2.0f * row_step));
    ImGui::Dummy(ImVec2(1.0f, h));
  }
  g_last_prop = WidgetRect{g_vec3_layout.badge[0].x0, g_vec3_layout.badge[0].y0, g_vec3_layout.field[2].x1, g_vec3_layout.field[2].y1};
  ImGui::PopID();
  return it;
}

PropItem prop_float(const char *label, float *v, float speed, float min, float max, const char *fmt) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  const ImGuiSliderFlags sf = (min < max) ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
  accumulate(it, drag_float_temiz("##v", v, speed, min, max, fmt, sf));
  ImGui::PopID();
  return it;
}

PropItem prop_int(const char *label, int *v, int min, int max, const char *fmt) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  // Surukleme (kaydirac degil): tamsayi alanlari (klip indeksi, sayac) icin
  // Unity'nin metin alani gibi okunur; 0.2 hiz = 5 piksel/birim.
  const ImGuiSliderFlags sf = (min < max) ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
  accumulate(it, ImGui::DragInt("##v", v, 0.2f, min, max, fmt ? fmt : "%d", sf));
  ImGui::PopID();
  return it;
}

PropItem prop_text(const char *label, char *buf, uint32_t cap) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  accumulate(it, ImGui::InputText("##v", buf, cap));
  ImGui::PopID();
  return it;
}

PropItem prop_color(const char *label, float rgb[3]) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  const ImGuiStyle &s = ImGui::GetStyle();
  const float w = ImGui::GetContentRegionAvail().x - g_row_trailing; // ayrilmis sag pay (prop_reserve_trailing)
  const float h = ImGui::GetFrameHeight();
  ImGuiStorage *st = ImGui::GetStateStorage();
  const ImGuiID k_open = ImGui::GetID("acik"), k_seen = ImGui::GetID("kare");
  const ImGuiID k_c[3] = {ImGui::GetID("r0"), ImGui::GetID("g0"), ImGui::GetID("b0")};
  // Widget bir onceki kare cizilmediyse (varlik degisti) acik-durumu BAYATTIR:
  // sessizce sifirla; yoksa baska bir varligin rengine geri alma islemi yazilir.
  bool was_open = st->GetInt(k_open, 0) != 0;
  if (was_open && st->GetInt(k_seen, -2) != ImGui::GetFrameCount() - 1) { was_open = false; st->SetInt(k_open, 0); }

  const ImVec4 col(rgb[0], rgb[1], rgb[2], 1.0f);
  const bool clicked = ImGui::ColorButton("##sw", col, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoTooltip, ImVec2(w, h));
  const WidgetRect r = item_rect();
  g_last_prop = r;
  // Altigen kod ornegin icinde, sagda; acik renkte koyu, koyu renkte acik yazi.
  char hex[16];
  auto to8 = [](float f) { return (int)(f <= 0 ? 0 : f >= 1 ? 255 : f * 255.0f + 0.5f); };
  std::snprintf(hex, sizeof hex, "#%02X%02X%02X", to8(rgb[0]), to8(rgb[1]), to8(rgb[2]));
  const float lum = 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
  ImGui::PushFont(nullptr, s.FontSizeBase * 0.88f);
  const ImVec2 hs = ImGui::CalcTextSize(hex);
  ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(r.x1 - hs.x - s.FramePadding.x, r.y0 + (h - hs.y) * 0.5f),
                                      // U11 C6: murekkep TEMADAN BAGIMSIZ (ornegin rengine gore): Bg0 acik temada acik
                                      // gri — acik ornekte beyaz uzerine beyaz kaliyordu.
                                      lum > 0.55f ? (ImU32)editor_koyu_murekkep(0.85f) : tone_u32(Tone::White, 0.85f), hex);
  ImGui::PopFont();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s  (%.3f, %.3f, %.3f)", hex, rgb[0], rgb[1], rgb[2]);

  if (clicked) {
    ImGui::OpenPopup("secici");
    st->SetFloat(k_c[0], rgb[0]);
    st->SetFloat(k_c[1], rgb[1]);
    st->SetFloat(k_c[2], rgb[2]);
    st->SetInt(k_open, 1);
    it.activated = true;
  }
  bool open_now = false;
  ImGui::SetNextWindowPos(ImVec2(r.x0, r.y1 + s.ItemInnerSpacing.y * 0.5f));
  if (ImGui::BeginPopup("secici")) {
    open_now = true;
    ImGui::SetNextItemWidth(std::floor(s.FontSizeBase * 13.0f));
    it.changed |= ImGui::ColorPicker3("##p", rgb,
                                      ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_NoSidePreview |
                                          ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_DisplayHex);
    ImGui::EndPopup();
  }
  if (open_now) st->SetInt(k_seen, ImGui::GetFrameCount());
  if ((was_open || clicked) && !open_now) {
    st->SetInt(k_open, 0);
    it.deactivated = true;
    it.deactivated_after_edit = rgb[0] != st->GetFloat(k_c[0]) || rgb[1] != st->GetFloat(k_c[1]) || rgb[2] != st->GetFloat(k_c[2]);
  }
  ImGui::PopID();
  return it;
}

PropItem prop_check(const char *label, bool *v) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  g_label_kutu = ImGui::GetFrameHeight(); // etiket tasabilir; kutu genisligi kadar yer kalsin
  prop_label(label);
  if (g_label_tasti) ImGui::SetCursorScreenPos(ImVec2(g_row_right - ImGui::GetFrameHeight(), ImGui::GetCursorScreenPos().y));
  accumulate(it, ImGui::Checkbox("##v", v));
  ImGui::PopID();
  return it;
}

PropItem prop_combo(const char *label, int *v, const char *items_zero_separated) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  accumulate(it, ImGui::Combo("##v", v, items_zero_separated));
  ImGui::PopID();
  return it;
}

PropItem prop_asset(const char *label, int *index, const char (*names)[128], uint32_t count) {
  if (!prop_row_visible(label)) return PropItem{};
  PropItem it;
  ImGui::PushID(label);
  prop_label(label);
  const ImGuiStyle &s = ImGui::GetStyle();
  const bool has = (count > 0 && names != nullptr);
  const char *cur = (has && index && *index >= 0 && (uint32_t)*index < count) ? names[*index] : "-";
  char preview[160];
  // U11 C3: onizlemede DOSYA ADI (klasor ve .gltf/.glb/.tpr yok): 1280x720'de "lod_spher…", "checker_…" kesiliyordu.
  // Acilan listede ve ipucunda tam yol kalir.
  char kisa[128];
  {
    const char *b = cur;
    for (const char *q = cur; *q; q++) if (*q == '/' || *q == '\\') b = q + 1;
    std::snprintf(kisa, sizeof kisa, "%s", b);
    if (char *nk = std::strrchr(kisa, '.'))
      if (!std::strcmp(nk, ".gltf") || !std::strcmp(nk, ".glb") || !std::strcmp(nk, ".tpr")) *nk = 0;
  }
  {
    // Kullanici verisi (keyfi uzunlukta dosya adi): "…" + ipucunda tam ad beklenen kalip; UX kisaltma olcumu
    // BIZIM etiketlerimizi sayar, bunu degil.
    void (*kk)(const char *) = g_editor_kisaltma_kanca;
    g_editor_kisaltma_kanca = nullptr;
    editor_ellipsize(kisa, ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - s.FramePadding.x * 2.0f, preview, sizeof preview);
    g_editor_kisaltma_kanca = kk;
  }
  if (!has) ImGui::BeginDisabled();
  const bool open = ImGui::BeginCombo("##v", preview);
  if (has && std::strcmp(preview, cur) != 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", cur);
  // Etkinlik bayraklari KUTUNUN kendisinden (liste acikken "son oge" bir
  // Selectable olurdu). Deger degisimi asagida listeden isaretlenir.
  accumulate(it, false);
  if (open) {
    const float lw = ImGui::GetContentRegionAvail().x;
    for (uint32_t i = 0; i < count; i++) {
      ImGui::PushID((int)i);
      char row[160];
      editor_ellipsize(names[i], lw, row, sizeof row);
      const bool sel = index && *index == (int)i;
      if (ImGui::Selectable(row, sel)) {
        if (index && *index != (int)i) { *index = (int)i; it.changed = true; }
      }
      if (std::strcmp(row, names[i]) != 0 && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", names[i]);
      if (sel) ImGui::SetItemDefaultFocus();
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  if (!has) ImGui::EndDisabled();
  if (std::strcmp(preview, cur) != 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", cur);
  ImGui::PopID();
  return it;
}

void section_label(const char *text) {
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::Dummy(ImVec2(0, s.ItemSpacing.y * 0.4f));
  // Boyut TEK KAYNAKTAN: docs/engine/EDITOR-TASARIM.md §4 tipografi olcegi.
  push_text_size(TextSize::Sm);
  ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::TextDim));
  // Dar panelde "…" ile kirpilir, tam metin ipucunda (U5 olcumu: 1366x768'de 286 px baslik 276 px'e
  // sigmiyordu).
  char kb[160];
  editor_ellipsize(text, ImGui::GetContentRegionAvail().x, kb, sizeof kb);
  ImGui::TextUnformatted(kb);
  if (std::strcmp(kb, text) != 0 && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
  ImGui::PopStyleColor();
  pop_text_size();
  const ImVec2 t0 = ImGui::GetItemRectMin(), t1 = ImGui::GetItemRectMax();
  const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float y = std::floor((t0.y + t1.y) * 0.5f) + 0.5f;
  const float x0 = t1.x + s.ItemInnerSpacing.x;
  if (x_end - x0 > 8.0f) ImGui::GetWindowDrawList()->AddLine(ImVec2(x0, y), ImVec2(x_end, y), tone_u32(Tone::Line), 1.0f);
}

// =============================================================================
// Bilesen basligi
// =============================================================================

bool component_header(const char *icon, const char *name, bool *enabled, bool *remove_clicked, bool default_open, Tone icon_tone) {
  if (remove_clicked) *remove_clicked = false;
  const ImGuiStyle &s = ImGui::GetStyle();
  const float h = ImGui::GetFrameHeight();
  const float indent = std::floor(s.IndentSpacing * 0.5f); // govde girintisi olculu (component_end ile AYNI)
  ImGui::PushStyleColor(ImGuiCol_Header, tone(Tone::Bg2));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, tone(Tone::Bg3));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, tone(Tone::Bg4));
  ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, indent);
  ImGuiTreeNodeFlags fl = ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_AllowOverlap |
                          ImGuiTreeNodeFlags_NoTreePushOnOpen; // TreePush'i biz yapariz (ID sirasi: bkz. asagisi)
  if (default_open) fl |= ImGuiTreeNodeFlags_DefaultOpen;
  // Metin bos: ok disinda her seyi biz cizeriz (renkli simge, kirpilmis ad).
  const bool open = ImGui::TreeNodeEx(name, fl, "%s", "");
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(3);
  const WidgetRect hr = item_rect();
  g_hdr_layout.header = hr;
  const bool on = enabled ? *enabled : true;

  // Ust ogeler baslik ID'si altinda (iki bilesenin "##on"u carpismasin).
  ImGui::PushID(name);
  float x = hr.x0 + s.FramePadding.x + ImGui::GetFontSize() + s.ItemInnerSpacing.x; // okun sagi
  // Etkin onay kutusu: basligin icinde biraz kucuk (dikey FramePadding yarim).
  g_hdr_layout.check = WidgetRect{};
  if (enabled) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(s.FramePadding.x, std::floor(s.FramePadding.y * 0.5f)));
    const float ch = ImGui::GetFrameHeight();
    ImGui::SetCursorScreenPos(ImVec2(x, std::floor(hr.y0 + (h - ch) * 0.5f)));
    ImGui::Checkbox("##on", enabled);
    ImGui::PopStyleVar();
    g_hdr_layout.check = item_rect();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", *enabled ? "Bileşen etkin" : "Bileşen devre dışı");
    x = g_hdr_layout.check.x1 + s.ItemInnerSpacing.x;
  }
  // Kaldir dugmesi: sagda, hayalet.
  const float bw = std::floor(ImGui::GetFontSize() + s.FramePadding.y);
  const float bx = hr.x1 - bw - std::floor(s.FramePadding.x * 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(bx, std::floor(hr.y0 + (h - bw) * 0.5f)));
  if (ghost_button("\xE2\x9C\x95", bw) && remove_clicked) *remove_clicked = true; // ✕
  g_hdr_layout.remove = item_rect();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Bileşeni kaldır");
  ImGui::PopID();

  // Simge + ad (cizim listesi; oge degil, basligin tiklamasini bolmez).
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float ty = std::floor(hr.y0 + (h - ImGui::GetFontSize()) * 0.5f);
  if (icon && *icon) {
    dl->AddText(ImVec2(x, ty), on ? tone_u32(icon_tone) : tone_u32(icon_tone, 0.45f), icon);
    x += ImGui::CalcTextSize(icon).x + s.ItemInnerSpacing.x;
  }
  char nb[96];
  const float name_w = bx - s.ItemInnerSpacing.x - x;
  editor_ellipsize(name, name_w, nb, sizeof nb);
  dl->AddText(ImVec2(x, ty), on ? tone_u32(Tone::Text) : tone_u32(Tone::TextDim), nb);
  // Kirpildiysa tam ad basligin ipucunda (baslik dikdortgeni uzerinde).
  if (std::strcmp(nb, name) != 0 && ImGui::IsMouseHoveringRect(ImVec2(hr.x0, hr.y0), ImVec2(hr.x1, hr.y1))) ImGui::SetTooltip("%s", name);

  // Imleci basligin altina; x mevcut girinti baslangicinda kalir (ItemSize
  // her ogeden sonra satir basina doner).
  ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, hr.y1 + s.ItemSpacing.y));
  if (open) {
    // TreeNodeEx icindeki TreePush'i kapattik: ust ogelerin PushID/PopID'si
    // agac ID'sinin ICINE degil DISINA dussun (yigin LIFO; yoksa PopID agacin
    // kimligini dusurur). Girinti burada, component_end'de Unindent+PopID.
    ImGui::Indent(indent);
    ImGui::PushID(name);
  }
  return open;
}

void component_end() {
  const float indent = std::floor(ImGui::GetStyle().IndentSpacing * 0.5f);
  ImGui::PopID();
  ImGui::Unindent(indent);
  ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y * 0.6f));
}

// "Bilesen ekle" listesi dugmenin ALTINA aciliyordu; dugme panelin dibindeyken liste ekranin disina
// tasiyor ve yalniz arama kutusu gorunuyordu (arayuz surucusu, 2026-11-06). Altta yer yoksa (ekranin
// alt yarisi) liste dugmenin USTUNE acilir; her iki durumda da yukseklik kalan alanla sinirli (kaydirilir).
static void bilesen_listesi_konumla(const WidgetRect &b) {
  const ImGuiStyle &s = ImGui::GetStyle();
  const ImGuiViewport *vp = ImGui::GetMainViewport();
  const float ust = vp->WorkPos.y, alt = vp->WorkPos.y + vp->WorkSize.y;
  const float asagi = alt - b.y1, yukari = b.y0 - ust;
  const bool yukari_ac = asagi < 320.0f && yukari > asagi;
  const float yer = (yukari_ac ? yukari : asagi) - s.ItemInnerSpacing.y - 4.0f;
  if (yukari_ac) ImGui::SetNextWindowPos(ImVec2(b.x0, b.y0 - s.ItemInnerSpacing.y * 0.5f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
  else ImGui::SetNextWindowPos(ImVec2(b.x0, b.y1 + s.ItemInnerSpacing.y * 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(b.x1 - b.x0, 0.0f), ImVec2(b.x1 - b.x0, yer > 120.0f ? yer : 120.0f));
}

int component_add_button(const char *const *names, uint32_t count) {
  int chosen = -1;
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushID("bilesen_ekle");
  ImGui::Dummy(ImVec2(0, s.ItemSpacing.y * 0.6f));
  if (ImGui::Button("+  Bileşen ekle", ImVec2(-FLT_MIN, 0))) ImGui::OpenPopup("liste");
  const WidgetRect b = item_rect();
  bilesen_listesi_konumla(b);
  if (ImGui::BeginPopup("liste")) {
    if (count == 0) ImGui::TextDisabled("Eklenecek bileşen kalmadı");
    for (uint32_t i = 0; i < count; i++) {
      ImGui::PushID((int)i);
      if (ImGui::Selectable(names[i])) chosen = (int)i;
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return chosen;
}

// =============================================================================
// Olustur / bilesen ekle agaci (veri tablolari + cizim)
// =============================================================================
// Bilesen satirlarindaki `code` alani content::kSceneXxx BITIDIR ve bilerek
// isimli sabitten yaziliyor: ham "1u << 5" yazilsaydi scene.hpp'de bir bit
// numarasi kaydiginda menu SESSIZCE yanlis bileseni eklerdi.
//
// SIMGELER: depoda artik bir IKON FONTU var (assets/fonts/MaterialIcons-
// Regular.ttf; editor_ui.cpp onu metin atlasina MergeMode ile birlestirir),
// bu yuzden Material'da net bir karsiligi olan satirlar ICON_MD_* makrosunu
// kullanir. Karsiligi olmayan ya da metin glifi daha okunur olan satirlar
// DejaVuSans kod noktasinda birakildi. Emoji (U+1F3A5, U+1F50A) HICBIR
// fontta yok -- menude tofu kutusu cizerdi, kullanilmaz.
const CreateMenuItem kCompModel[] = {
    {"Model (glTF)", "\xE2\x97\x86", content::kSceneModel, nullptr, 0}, // ◆
    {"Malzeme (PBR)", ICON_MD_COLOR_LENS, content::kSceneModel, nullptr, 0},
    {"Animasyon", "\xE2\x86\xBB", content::kSceneAnim, nullptr, 0},     // ↻
};
const CreateMenuItem kCompLight[] = {
    {"I\xC5\x9F\xC4\xB1k", "\xE2\x98\x80", content::kSceneLight, nullptr, 0}, // ☀
};
const CreateMenuItem kCompPhysics[] = {
    {"Fizik G\xC3\xB6vdesi", "\xE2\x97\xBC", content::kSceneBody, nullptr, 0},         // ◼
    {"Karakter Kontrolc\xC3\xBC", "\xE2\x8A\x99", content::kSceneCharacter, nullptr, 0}, // ⊙
    {"Fizik Eklemi", ICON_MD_LINK, content::kSceneJoint, nullptr, 0},
};
const CreateMenuItem kCompCamera[] = {
    {"Kamera", ICON_MD_VIDEOCAM, content::kSceneCamera, nullptr, 0},
};
const CreateMenuItem kCompAudio[] = {
    {"Ses Kayna\xC4\x9F\xC4\xB1", ICON_MD_VOLUME_UP, content::kSceneAudio, nullptr, 0},
    {"Yank\xC4\xB1 Alan\xC4\xB1", ICON_MD_WAVES, content::kSceneReverb, nullptr, 0},
};
const CreateMenuItem kCompScript[] = {
    {"Davran\xC4\xB1\xC5\x9F (betik)", ICON_MD_BOLT, content::kSceneScript, nullptr, 0},
};
const CreateMenuItem kCompEnvironment[] = {
    {"Arazi", ICON_MD_TERRAIN, content::kSceneTerrain, nullptr, 0},
    {"Su", ICON_MD_WATER, content::kSceneWater, nullptr, 0},
    // ▦ (U+25A6): izgarali kare = voksel kafesi. Material'da karsiligi yok.
    {"Voksel D\xC3\xBCnyas\xC4\xB1", "\xE2\x96\xA6", content::kSceneVoxel, nullptr, 0},
    // Simgeler main'in Material Icons ailesinden kaliyor (tools/icon_check.py
    // kapisi bunlari denetliyor); PR #7'nin ham U+25C9/U+2601 gliflerine
    // donulmedi. Etiket PR #7'den: gokyuzu paneli artik atmosferi de
    // (gunun saati, turbidite) tasiyor.
    {"G\xC3\xB6ky\xC3\xBCz\xC3\xBC & Atmosfer", ICON_MD_CLOUD, content::kSceneSkybox, nullptr, 0},
    {"Yans\xC4\xB1ma Sondas\xC4\xB1", ICON_MD_LENS, content::kSceneRefProbe, nullptr, 0},
    {"R\xC3\xBCzgar Alan\xC4\xB1", "\xE2\x86\xAF", content::kSceneWind, nullptr, 0}, // ↯
};
const CreateMenuItem kCompAI[] = {
    {"Yapay Zeka Ajan\xC4\xB1", ICON_MD_DIRECTIONS_RUN, content::kSceneNavAgent, nullptr, 0},
};
const CreateMenuItem kCompGameplay[] = {
    // ♥ (U+2665): Kalp
    {"Can / Z\xC4\xB1rh", "\xE2\x99\xA5", content::kSceneHealth, nullptr, 0},
    // ⚔ (U+2694): Kiliclar
    {"B\xC3\xBCy\xC3\xBC / Yetenek", "\xE2\x9A\x94", content::kSceneAbility, nullptr, 0},
    // ▣ (U+25A3): Kutu (Envanter cantasi gibi)
    {"Envanter", "\xE2\x96\xA3", content::kSceneInventory, nullptr, 0},
};
const CreateMenuItem kCompVFX[] = {
    {"Partik\xC3\xBCl Yay\xC4\xB1""c\xC4\xB1", "\xE2\x88\xB4", content::kSceneParticle, nullptr, 0},
};
const CreateMenuItem kComponentMenu[] = {
    {"G\xC3\xB6r\xC3\xBCnt\xC3\xBC", nullptr, 0, kCompModel, 3},
    {"G\xC3\xB6rsel Efektler", nullptr, 0, kCompVFX, 1},
    {"\xC3\x87" "evre", nullptr, 0, kCompEnvironment, 6},
    {"I\xC5\x9F\xC4\xB1k", nullptr, 0, kCompLight, 1},
    {"Fizik", nullptr, 0, kCompPhysics, 3},
    {"Kamera", nullptr, 0, kCompCamera, 1},
    {"Ses", nullptr, 0, kCompAudio, 2},
    {"Betik", nullptr, 0, kCompScript, 1},
    {"Yapay Zeka", nullptr, 0, kCompAI, 1},
    {"Oynan\xC4\xB1\xC5\x9F", nullptr, 0, kCompGameplay, 3},
};
const uint32_t kComponentMenuCount = (uint32_t)(sizeof(kComponentMenu) / sizeof(kComponentMenu[0]));

namespace {

// Etiketi "<glif>  <ad>" olarak tek tampona yazar (glif yoksa yalniz ad).
void menu_label(const CreateMenuItem &it, char *out, uint32_t cap) {
  if (it.icon) std::snprintf(out, cap, "%s  %s", it.icon, it.label);
  else std::snprintf(out, cap, "%s", it.label);
}

// Kategoride GOSTERILECEK bir yaprak kaldi mi? Baslik cizilmeden once
// sorulur. Zaten eklenmis bilesenler gizlendigi icin bu, suzgec KAPALIYKEN de
// olabilir: sorulmazsa acildiginda bombos cikan bir "Ses" basligi kalir.
bool category_has_visible_leaf(const CreateMenuItem *items, uint32_t count, uint32_t existing, const char *filter) {
  for (uint32_t i = 0; i < count; i++) {
    const CreateMenuItem &it = items[i];
    if (it.children) {
      if (category_has_visible_leaf(it.children, it.child_count, existing, filter)) return true;
      continue;
    }
    if (existing & (uint32_t)it.code) continue;
    if (filter && filter[0] && !hierarchy_filter_match(it.label, filter)) continue;
    return true;
  }
  return false;
}

// Bilesen agaci. Suzgec ACIKKEN kategori acilir dugum DEGIL duz basliktir:
// aranan sey katlanmis bir dalda saklanmasin. Donus: bu kare bir yaprak
// secildi (*chosen = bilesen biti).
bool draw_component_tree(const CreateMenuItem *items, uint32_t count, uint32_t existing, const char *filter,
                         uint32_t *chosen) {
  bool ret = false;
  char buf[128];
  const bool filtering = filter && filter[0];
  for (uint32_t i = 0; i < count; i++) {
    const CreateMenuItem &it = items[i];
    if (it.children) {
      if (!category_has_visible_leaf(it.children, it.child_count, existing, filter)) continue;
      menu_label(it, buf, (uint32_t)sizeof buf);
      bool open = true;
      if (!filtering) open = ImGui::TreeNodeEx(buf, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanFullWidth);
      else ImGui::TextUnformatted(buf);
      if (open) {
        if (draw_component_tree(it.children, it.child_count, existing, filter, chosen)) ret = true;
        if (!filtering) ImGui::TreePop();
      }
      continue;
    }
    if (existing & (uint32_t)it.code) continue;
    if (filtering && !hierarchy_filter_match(it.label, filter)) continue;
    menu_label(it, buf, (uint32_t)sizeof buf);
    // Oyunda etkisi olmayan bilesen soluk + ipucu (content::kSceneNotInGameMask,
    // Tuzaklar 8ez): eklemeden ONCE bilinsin. Secilebilir kalir -- editorde duzenleme
    // ve kayit calisiyor, yalniz oyuna gitmiyor.
    const bool oyunda_yok = ((uint32_t)it.code & content::kSceneNotInGameMask) != 0;
    if (oyunda_yok) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool secildi = ImGui::Selectable(buf);
    if (oyunda_yok) {
      ImGui::PopStyleColor();
      ImGui::SetItemTooltip("Oyunda henüz çalışmaz (yalnız editörde)");
    }
    if (secildi) {
      *chosen = (uint32_t)it.code;
      ret = true;
    }
  }
  return ret;
}

} // namespace

uint32_t component_add_button(const CreateMenuItem *items, uint32_t count, uint32_t existing_components) {
  uint32_t chosen = 0;
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushID("bilesen_ekle_agac");
  ImGui::Dummy(ImVec2(0, s.ItemSpacing.y * 0.6f));
  if (ImGui::Button("+  Bileşen ekle", ImVec2(-FLT_MIN, 0))) ImGui::OpenPopup("liste");
  const WidgetRect b = item_rect();
  bilesen_listesi_konumla(b);
  if (ImGui::BeginPopup("liste")) {
    // Suzgec POPUP'A aittir (acilista sifirlanip odaklanir, secimde temizlenir):
    // sahnenin durumu degil, acilir pencerenin gecici hali. Sabit tampon --
    // ayirma yok, "STL yok / new yok" kurali korunur.
    static char filter[64] = {0};
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::IsWindowAppearing()) {
      filter[0] = 0;
      ImGui::SetKeyboardFocusHere();
    }
    // Buyutec IKON FONTUNDAN gelir (U+2315 DejaVuSans'ta yok). hierarchy_search
    // simgeyi hala cizgiyle ciziyor: orada ikon metnin icinde degil kutunun
    // uzerinde duruyor ve her olcekte keskin kalmasi gerekiyor.
    ImGui::InputTextWithHint("##arama", ICON_MD_SEARCH " Ara...", filter, sizeof filter);
    ImGui::Separator();
    if (count == 0 || !category_has_visible_leaf(items, count, existing_components, nullptr)) {
      ImGui::TextDisabled("Eklenecek bileşen kalmadı");
    } else if (draw_component_tree(items, count, existing_components, filter, &chosen)) {
      filter[0] = 0;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return chosen;
}

// --- Varlik olustur agaci -----------------------------------------------------
// Yaprak kodlari editor_app'in do_add() dalidir. 8/10/11 ve 20..24 AYNI ZAMANDA
// content/primitives.hpp yuva numaralaridir (kPrimPlane/kPrimCube/kPrimCapsule
// ...); bu esitlik bilerek kuruldu, menu koduyla ilkel yuvasi arasinda esleme
// tablosu tutulmuyor.
const CreateMenuItem kCreate3D[] = {
    {"K\xC3\xBCp", "\xE2\x97\xBC", 10, nullptr, 0},     // ◼
    {"K\xC3\xBCre", "\xE2\x97\x8F", 11, nullptr, 0},    // ●
    {"Kaps\xC3\xBCl", "\xE2\x97\xBC", 20, nullptr, 0},  // ◼
    {"Silindir", "\xE2\x97\xBC", 21, nullptr, 0},   // ◼
    {"Koni", "\xE2\x97\xBC", 22, nullptr, 0},       // ◼
    {"D\xC3\xBCzlem / Zemin", "\xE2\x96\xAC", 8, nullptr, 0},   // ▬
    {"D\xC3\xB6rtgen", "\xE2\x96\xAC", 23, nullptr, 0}, // ▬
    {"Simit", "\xE2\x97\xBC", 24, nullptr, 0},      // ◼
    {"\xC3\x87okgen (\xC3\xA7iz)", ICON_MD_PENTAGON, 80, nullptr, 0}, // P2: zemine tıkla-nokta, Enter
};
const CreateMenuItem kCreateLight[] = {
    {"Y\xC3\xB6nl\xC3\xBC G\xC3\xBCne\xC5\x9F", "\xE2\x98\x80", 14, nullptr, 0}, // ☀
    {"I\xC5\x9F\xC4\xB1k H\xC3\xBCzmeli G\xC3\xBCne\xC5\x9F", ICON_MD_WB_SUNNY, 19, nullptr, 0},
    {"Nokta I\xC5\x9F\xC4\xB1k", "\xE2\x97\x8F", 3, nullptr, 0},                           // ●
    {"Spot I\xC5\x9F\xC4\xB1k", "\xE2\x86\x98", 15, nullptr, 0},                         // ↘
    {"Hacimsel I\xC5\x9F\xC4\xB1k H\xC3\xBCzmesi", ICON_MD_AUTO_AWESOME, 64, nullptr, 0},
    {"Hacimsel Spot I\xC5\x9F\xC4\xB1k", ICON_MD_FLASHLIGHT_ON, 63, nullptr, 0},
    {"Alan / Dikd\xC3\xB6rtgen", "\xE2\x96\xAD", 16, nullptr, 0},
    {"T\xC3\xBCp / Kaps\xC3\xBCl I\xC5\x9F\xC4\xB1k", "\xE2\x95\x90", 17, nullptr, 0},
    {"Disk I\xC5\x9F\xC4\xB1k", "\xE2\x97\x89", 18, nullptr, 0},
};
const CreateMenuItem kCreateEnvironment[] = {
    {"G\xC3\xB6ky\xC3\xBCz\xC3\xBC & Atmosfer", "\xE2\x98\x81", 36, nullptr, 0}, // ☁
    {"Prosed\xC3\xBCrel Arazi", "\xE2\x96\xB2", 31, nullptr, 0},              // ▲
    {"Dinamik Su", "\xE2\x89\x88", 32, nullptr, 0},                         // ≈
    {"Voksel D\xC3\xBCnyas\xC4\xB1", "\xE2\x96\xA6", 33, nullptr, 0},                  // ▦
    {"R\xC3\xBCzgar Alan\xC4\xB1", "\xE2\x86\xAF", 34, nullptr, 0},                    // ↯
};
const CreateMenuItem kCreateVolumes[] = {
    {"3B Hacimsel Sis", ICON_MD_CLOUD, 46, nullptr, 0},
    {"Yatay Zemin Sisi", "\xE2\x96\xAC", 70, nullptr, 0},
    {"Konik Baca Sisi / Duman Jeti", "\xE2\x96\xBC", 71, nullptr, 0},
    {"Silindirik Kuyu / \xC5\x9E""aft Sisi", "\xE2\x95\x91", 72, nullptr, 0},
    {"Portal / Halka Sisi", "\xE2\x97\x8E", 73, nullptr, 0},
    {"Voksel Duman / Dinamik Sis", ICON_MD_BLUR_ON, 74, nullptr, 0},
    {"Tetikleyici Hacim", "\xE2\x97\xA3", 47, nullptr, 0},
    {"Engelleme Hacmi", "\xE2\x96\xA3", 48, nullptr, 0},
    {"Yans\xC4\xB1ma Sondas\xC4\xB1", "\xE2\x97\x89", 37, nullptr, 0},
    {"I\xC5\x9F\xC4\xB1k Hacmi Sondas\xC4\xB1", "\xE2\x97\x87", 45, nullptr, 0},
    {"Yank\xC4\xB1 Alan\xC4\xB1", "\xE2\x97\x8E", 44, nullptr, 0},
};
const CreateMenuItem kCreateVFX[] = {
    {"Yang\xC4\xB1n & Ate\xC5\x9F", "\xE2\x9A\xA1", 35, nullptr, 0},
    {"Duman & Toz", "\xE2\x96\x91", 60, nullptr, 0},
    {"K\xC4\xB1v\xC4\xB1lc\xC4\xB1m & \xC3\x87" "arp\xC4\xB1\xC5\x9Fma", "\xE2\x9A\xA1", 61, nullptr, 0},
    {"Ya\xC4\x9Fmur & F\xC4\xB1rt\xC4\xB1na (Rain & Storm)", "\xE2\x98\x94", 62, nullptr, 0},
    {"Kar & Tipi (Snow & Blizzard)", "\xE2\x97\x8B", 66, nullptr, 0},
    {"B\xC3\xBCy\xC3\xBC & I\xC5\x9F\xC4\xB1lt\xC4\xB1", "\xE2\x9C\xA6", 67, nullptr, 0},
    {"\xC3\x96zel Partik\xC3\xBCl Yay\xC4\xB1""c\xC4\xB1", "\xE2\x88\xB4", 68, nullptr, 0},
};
const CreateMenuItem kCreatePhysics[] = {
    {"Sabit Kutu G\xC3\xB6vde", "\xE2\x96\xA1", 4, nullptr, 0},    // □
    {"Sabit K\xC3\xBCre G\xC3\xB6vde", "\xE2\x97\x8B", 5, nullptr, 0},  // ○
    {"Dinamik Kutu G\xC3\xB6vde", "\xE2\x96\xA7", 6, nullptr, 0},  // ▧
    {"Dinamik K\xC3\xBCre G\xC3\xB6vde", "\xE2\x97\x8D", 7, nullptr, 0}, // ◍
    {"Karakter Kontrolc\xC3\xBC", "\xE2\x8A\x99", 30, nullptr, 0},
    {"Fizik Eklemi", "\xE2\x88\x9E", 43, nullptr, 0},
};
const CreateMenuItem kCreateGameplay[] = {
    {"Can & Z\xC4\xB1rh Varl\xC4\xB1\xC4\x9F\xC4\xB1", "\xE2\x99\xA5", 40, nullptr, 0},
    {"B\xC3\xBCy\xC3\xBC / Yetenek Varl\xC4\xB1\xC4\x9F\xC4\xB1", "\xE2\x9A\x94", 41, nullptr, 0},
    {"Sand\xC4\xB1k / Envanter", "\xE2\x96\xA3", 42, nullptr, 0},
    {"Yapay Zeka Ajan\xC4\xB1", "\xE2\x86\x92", 39, nullptr, 0},
};
const CreateMenuItem kCreateAudio[] = {
    {"3B Ses Kayna\xC4\x9F\xC4\xB1", ICON_MD_VOLUME_UP, 13, nullptr, 0},
    {"Yank\xC4\xB1 Alan\xC4\xB1", "\xE2\x97\x8E", 44, nullptr, 0},
};
const CreateMenuItem kCreateTemplates[] = {
    {"Fizik Test Odas\xC4\xB1 (Zemin + D\xC3\xBC\xC5\x9F" "enler)", ICON_MD_SCIENCE, 50, nullptr, 0},
    {"Do\xC4\x9F" "a Paketi (G\xC3\xBCne\xC5\x9F + Skybox + Su)", ICON_MD_LANDSCAPE, 51, nullptr, 0},
    {"RPG Sahnesi (Karakter + Yetenek + Sand\xC4\xB1k)", "\xE2\x9A\x94", 52, nullptr, 0},
};
const CreateMenuItem kCreateMenu[] = {
    {"Bo\xC5\x9F Varl\xC4\xB1k", "\xE2\x97\x8B", 1, nullptr, 0}, // ○
    {"Model (glTF)", "\xE2\x97\x86", 2, nullptr, 0},     // ◆
    {"Animasyonlu Model", "\xE2\x86\xBB", 9, nullptr, 0},   // ↻
    {"3B Nesneler", "\xE2\x96\xA0", 0, kCreate3D, (uint32_t)(sizeof(kCreate3D) / sizeof(kCreate3D[0]))},
    {"I\xC5\x9F\xC4\xB1k & Ayd\xC4\xB1nlatma", "\xE2\x98\x80", 0, kCreateLight, (uint32_t)(sizeof(kCreateLight) / sizeof(kCreateLight[0]))},
    {"\xC3\x87" "evre & Do\xC4\x9F" "a", "\xE2\x96\xB2", 0, kCreateEnvironment, (uint32_t)(sizeof(kCreateEnvironment) / sizeof(kCreateEnvironment[0]))},
    {"\xC3\x87" "evre Hacimleri", "\xE2\x97\x89", 0, kCreateVolumes, (uint32_t)(sizeof(kCreateVolumes) / sizeof(kCreateVolumes[0]))},
    {"G\xC3\xB6rsel Efektler", "\xE2\x88\xB4", 0, kCreateVFX, (uint32_t)(sizeof(kCreateVFX) / sizeof(kCreateVFX[0]))},
    {"Fizik Nesneleri", "\xE2\x96\xA1", 0, kCreatePhysics, (uint32_t)(sizeof(kCreatePhysics) / sizeof(kCreatePhysics[0]))},
    {"Oynan\xC4\xB1\xC5\x9F & RPG", "\xE2\x9A\x94", 0, kCreateGameplay, (uint32_t)(sizeof(kCreateGameplay) / sizeof(kCreateGameplay[0]))},
    {"Ses & Akustik", ICON_MD_VOLUME_UP, 0, kCreateAudio, (uint32_t)(sizeof(kCreateAudio) / sizeof(kCreateAudio[0]))},
    {"Kamera Varl\xC4\xB1\xC4\x9F\xC4\xB1", ICON_MD_VIDEOCAM, 12, nullptr, 0},
    {"Davran\xC4\xB1\xC5\x9Fl\xC4\xB1 Nesne (betik)", ICON_MD_BOLT, 38, nullptr, 0},
    {"H\xC4\xB1zl\xC4\xB1 \xC5\x9E" "ablonlar", "\xE2\x9A\xA1", 0, kCreateTemplates, (uint32_t)(sizeof(kCreateTemplates) / sizeof(kCreateTemplates[0]))},
};
const uint32_t kCreateMenuCount = (uint32_t)(sizeof(kCreateMenu) / sizeof(kCreateMenu[0]));

// U11 B2: BASIT kipin agaci. Olcumde (2026-11-11) "+" 14 kategoriydi, bir kismi teknik ("Model (glTF)", "Cevre
// Hacimleri", "Oynanis & RPG"). Basit: oyun yapanin ilk haftada istedikleri, gunluk dille; kodlar AYNI do_add
// dallari (yeni tur yok). Tam liste Gelismis'te.
const CreateMenuItem kCreateBasitSekil[] = {
    {"K\xC3\xBCp", "\xE2\x97\xBC", 10, nullptr, 0},
    {"K\xC3\xBCre", "\xE2\x97\x8F", 11, nullptr, 0},
    {"Kaps\xC3\xBCl", "\xE2\x97\xBC", 20, nullptr, 0},
    {"Silindir", "\xE2\x97\xBC", 21, nullptr, 0},
    {"Koni", "\xE2\x97\xBC", 22, nullptr, 0},
    {"Zemin (d\xC3\xBCzlem)", "\xE2\x96\xAC", 8, nullptr, 0},
    {"\xC3\x87okgen (\xC3\xA7iz)", ICON_MD_PENTAGON, 80, nullptr, 0},
};
const CreateMenuItem kCreateBasitFizik[] = {
    {"D\xC3\xBC\xC5\x9F" "en kutu", "\xE2\x96\xA7", 6, nullptr, 0},
    {"Yuvarlanan top", "\xE2\x97\x8D", 7, nullptr, 0},
    {"Duvar / engel (sabit)", "\xE2\x96\xA1", 4, nullptr, 0},
    {"Karakter (oyuncu)", "\xE2\x8A\x99", 30, nullptr, 0},
};
const CreateMenuItem kCreateBasitIsik[] = {
    {"G\xC3\xBCne\xC5\x9F", "\xE2\x98\x80", 14, nullptr, 0},
    {"Lamba (nokta \xC4\xB1\xC5\x9F\xC4\xB1k)", "\xE2\x97\x8F", 3, nullptr, 0},
    {"Spot \xC4\xB1\xC5\x9F\xC4\xB1k", "\xE2\x86\x98", 15, nullptr, 0},
};
const CreateMenuItem kCreateBasitDoga[] = {
    {"G\xC3\xB6ky\xC3\xBCz\xC3\xBC", "\xE2\x98\x81", 36, nullptr, 0},
    {"Arazi", "\xE2\x96\xB2", 31, nullptr, 0},
    {"Su", "\xE2\x89\x88", 32, nullptr, 0},
};
const CreateMenuItem kCreateBasitEfekt[] = {
    {"Ate\xC5\x9F", "\xE2\x9A\xA1", 35, nullptr, 0},
    {"Duman", "\xE2\x96\x91", 60, nullptr, 0},
    {"Ya\xC4\x9Fmur", "\xE2\x98\x94", 62, nullptr, 0},
    {"Kar", "\xE2\x97\x8B", 66, nullptr, 0},
};
const CreateMenuItem kCreateMenuBasit[] = {
    {"\xC5\x9E" "ekiller", "\xE2\x96\xA0", 0, kCreateBasitSekil, (uint32_t)(sizeof(kCreateBasitSekil) / sizeof(kCreateBasitSekil[0]))},
    {"Fizikli nesneler", "\xE2\x96\xA1", 0, kCreateBasitFizik, (uint32_t)(sizeof(kCreateBasitFizik) / sizeof(kCreateBasitFizik[0]))},
    {"I\xC5\x9F\xC4\xB1k", "\xE2\x98\x80", 0, kCreateBasitIsik, (uint32_t)(sizeof(kCreateBasitIsik) / sizeof(kCreateBasitIsik[0]))},
    {"Do\xC4\x9F" "a", "\xE2\x96\xB2", 0, kCreateBasitDoga, (uint32_t)(sizeof(kCreateBasitDoga) / sizeof(kCreateBasitDoga[0]))},
    {"Efektler", "\xE2\x88\xB4", 0, kCreateBasitEfekt, (uint32_t)(sizeof(kCreateBasitEfekt) / sizeof(kCreateBasitEfekt[0]))},
    {"Kamera", ICON_MD_VIDEOCAM, 12, nullptr, 0},
    {"Ses kayna\xC4\x9F\xC4\xB1", ICON_MD_VOLUME_UP, 13, nullptr, 0},
    {"3B model (dosyadan)", "\xE2\x97\x86", 2, nullptr, 0},
    {"Bo\xC5\x9F nesne", "\xE2\x97\x8B", 1, nullptr, 0},
};
const uint32_t kCreateMenuBasitCount = (uint32_t)(sizeof(kCreateMenuBasit) / sizeof(kCreateMenuBasit[0]));

const CreateMenuItem *create_menu_items(bool gelismis, uint32_t *n) {
  if (n) *n = gelismis ? kCreateMenuCount : kCreateMenuBasitCount;
  return gelismis ? kCreateMenu : kCreateMenuBasit;
}

int create_menu_draw(const CreateMenuItem *items, uint32_t count) {
  int result = 0;
  char buf[128];
  for (uint32_t i = 0; i < count; i++) {
    const CreateMenuItem &it = items[i];
    menu_label(it, buf, (uint32_t)sizeof buf);
    if (it.children) {
      // Kategori = alt menu. BeginMenu tiklanabilir bir SONUC uretmez, o
      // yuzden kategorinin kendi `code`u burada kullanilmaz (0 kalir).
      if (ImGui::BeginMenu(buf)) {
        const int r = create_menu_draw(it.children, it.child_count);
        if (r) result = r;
        ImGui::EndMenu();
      }
      continue;
    }
    if (ImGui::MenuItem(buf)) result = it.code;
  }
  return result;
}

// =============================================================================
// Inspector baslik satiri
// =============================================================================

PropItem inspector_title(const char *icon, char *name, uint32_t cap, const char *subtitle, Tone icon_tone) {
  PropItem it;
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushID("baslik");
  push_text_size(TextSize::Lg); // olcek jetonu (docs/engine/EDITOR-TASARIM.md §4)
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(s.FramePadding.x, std::floor(s.FramePadding.y * 1.5f)));
  const float h = ImGui::GetFrameHeight();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  float x = p.x;
  if (icon && *icon) {
    const ImVec2 isz = ImGui::CalcTextSize(icon);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + s.FramePadding.x * 0.5f, std::floor(p.y + (h - isz.y) * 0.5f)), tone_u32(icon_tone), icon);
    x += isz.x + s.FramePadding.x * 0.5f + s.ItemInnerSpacing.x;
  }
  ImGui::SetCursorScreenPos(ImVec2(x, p.y));
  ImGui::SetNextItemWidth(-FLT_MIN);
  // Ad kutusu BASLIK gibi okunmali. Onceki hali (Bg3 %35) panelden ACIK bir
  // dikdortgen biraktigi icin "bos bir duzenleme alani" gibi duruyordu.
  // Modern desen: sakin haldeyken zemin YOK (duz baslik); girdi yuzu yalniz
  // ETKILESIMDE ortaya cikar -- uzerine gelince cokuk yuzey, yazarken daha
  // koyu. Hem baslik gibi okunur hem yeniden adlandirilabilir oldugu
  // kesfedilebilir kalir.
  ImGui::PushStyleColor(ImGuiCol_FrameBg, tone(Tone::Bg1, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, tone(Tone::Input));
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, tone(Tone::Bg0));
  ImGui::PushStyleColor(ImGuiCol_Border, tone(Tone::Line, 0.0f));
  accumulate(it, ImGui::InputText("##ad", name, cap));
  ImGui::PopStyleColor(4);
  ImGui::PopStyleVar();
  pop_text_size();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && !ImGui::IsItemActive()) ImGui::SetTooltip("Varlık adı (yeniden adlandırmak için tıkla)");
  if (subtitle && *subtitle) {
    push_text_size(TextSize::Sm);
    ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::TextDim));
    ImGui::SetCursorScreenPos(ImVec2(x + s.FramePadding.x, ImGui::GetCursorScreenPos().y - std::floor(s.ItemSpacing.y * 0.4f)));
    char sb[128];
    editor_ellipsize(subtitle, ImGui::GetContentRegionAvail().x - s.FramePadding.x, sb, sizeof sb);
    ImGui::TextUnformatted(sb);
    if (std::strcmp(sb, subtitle) != 0 && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", subtitle);
    ImGui::PopStyleColor();
    pop_text_size();
  }
  ImGui::Dummy(ImVec2(0, s.ItemSpacing.y * 0.2f));
  ImGui::Separator();
  ImGui::PopID();
  return it;
}

void inspector_empty(const char *hint) { centered_hint(hint); }

// =============================================================================
// Hiyerarsi
// =============================================================================

bool hierarchy_search(char *buf, uint32_t cap) {
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushID("ara");
  const float icon_w = std::floor(ImGui::GetFontSize() * 0.95f);
  const float h = ImGui::GetFrameHeight();
  // Metin buyutecin sagindan baslasin: sol FramePadding buyutulur (ImGui
  // paddingi iki yana esit uygular; sagdaki fazlalik ✕'e yer olur).
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(s.FramePadding.x + icon_w + s.ItemInnerSpacing.x, s.FramePadding.y));
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::SetNextItemAllowOverlap();
  bool changed = ImGui::InputTextWithHint("##q", "Ara…", buf, cap);
  ImGui::PopStyleVar();
  const WidgetRect r = item_rect();
  draw_magnifier(ImGui::GetWindowDrawList(), ImVec2(r.x0 + s.FramePadding.x + icon_w * 0.5f, std::floor((r.y0 + r.y1) * 0.5f)), icon_w,
                 tone_u32(Tone::TextDim));
  if (buf[0]) {
    const float bw = std::floor(ImGui::GetFontSize() + s.FramePadding.y);
    ImGui::SetCursorScreenPos(ImVec2(r.x1 - bw - std::floor(s.FramePadding.x * 0.5f), std::floor(r.y0 + (h - bw) * 0.5f)));
    if (ghost_button("\xE2\x9C\x95", bw)) { // ✕
      buf[0] = 0;
      changed = true;
      // Metin kutusu etkinken tampon disaridan silinirse ImGui kendi kopyasini
      // geri yazar; etkin ogeyi birakinca kutuyu tampondan yeniden okur.
      ImGui::ClearActiveID();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Süzgeci temizle");
  }
  ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, r.y1 + s.ItemSpacing.y));
  ImGui::PopID();
  return changed;
}

bool hierarchy_filter_match(const char *name, const char *filter) {
  if (!filter || !filter[0]) return true;
  if (!name) return false;
  char fn[256], ff[256];
  fold(name, fn, sizeof fn);
  fold(filter, ff, sizeof ff);
  return std::strstr(fn, ff) != nullptr;
}

// --- agac durumu (cagiran sahibi) --------------------------------------------
void HierarchyCollapse::set(uint32_t i, bool v) {
  if (i >= kMax) return;
  if (v) bits[i >> 5] |= 1u << (i & 31);
  else bits[i >> 5] &= ~(1u << (i & 31));
}
void HierarchyCollapse::clear() {
  for (uint32_t k = 0; k < (kMax + 31) / 32; k++) bits[k] = 0;
}
void HierarchyCollapse::after_remove(uint32_t removed) {
  if (removed >= kMax) return;
  for (uint32_t i = removed; i + 1 < kMax; i++) set(i, collapsed(i + 1));
  set(kMax - 1, false);
}
void HierarchyCollapse::after_insert(uint32_t at) {
  if (at >= kMax) return;
  for (uint32_t i = kMax - 1; i > at; i--) set(i, collapsed(i - 1));
  set(at, false);
}
void HierarchyRename::begin(int32_t i, const char *name) {
  index = i;
  std::snprintf(buf, sizeof buf, "%s", name ? name : "");
  focus = true;
}
void hierarchy_begin_rename(HierarchyState *st, int32_t index, const char *name) {
  if (st) st->rename.begin(index, name);
}

namespace {
// Satirin ortak govdesi. `st` null ise agac sureclerinin hicbiri acilmaz —
// eski duz hierarchy_row tam olarak bu yoldan geciyor (ikinci bir kopya yok).
HierarchyResult hierarchy_row_impl(int id, const HierarchyRow &r, HierarchyState *st) {
  HierarchyResult res;
  res.index = id;
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushID(id);
  const float fs = ImGui::GetFontSize();
  const float h = std::floor(fs + s.FramePadding.y * 1.5f);
  const float step = std::floor(fs * 0.85f); // bir derinlik kademesi
  const float indent = step * (float)r.depth;
  const float arrow_col = std::floor(fs * 0.9f);

  // --- yerinde ad duzenleme: satirin YERINE metin kutusu -----------------------
  if (st && st->rename.index == id) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(s.ItemSpacing.x, 2.0f));
    if (indent + arrow_col > 0) { ImGui::Dummy(ImVec2(indent + arrow_col, h)); ImGui::SameLine(0, 0); }
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (st->rename.focus) { ImGui::SetKeyboardFocusHere(); st->rename.focus = false; }
    const bool enter = ImGui::InputText("##ad", st->rename.buf, sizeof st->rename.buf,
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool left = ImGui::IsItemDeactivated();
    ImGui::PopStyleVar();
    g_row_layout.row = item_rect();
    std::snprintf(g_row_layout.text, sizeof g_row_layout.text, "%s", st->rename.buf);
    if (enter && st->rename.buf[0]) { // bos ad kabul edilmez (sessizce degil: kip acik kalir)
      res.action = HierarchyAction::Rename;
      std::snprintf(res.name, sizeof res.name, "%s", st->rename.buf);
      st->rename.cancel();
    } else if (enter || ImGui::IsKeyPressed(ImGuiKey_Escape) || (left && !enter)) {
      st->rename.cancel(); // Esc ya da odagi birakma: vazgec
    }
    ImGui::PopID();
    return res;
  }

  // Satirlar sik: dikey bosluk 2px; Selectable zemini boslugun yarisini kaplar.
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(s.ItemSpacing.x, 2.0f));
  ImGui::SetNextItemAllowOverlap(); // ok / gorunurluk / kilit satirin UZERINDE
  // Satir KIMLIGINI ImGui'ye bildirir: cagiran BeginMultiSelect/EndMultiSelect
  // arasinda ciziyorsa Shift+tik araligi ve kutu secimi bunun uzerinden yurur.
  // Coklu secim baglami YOKKEN islevsizdir (yalniz NextItemData'ya yazar), bu
  // yuzden kosulsuz cagrilabilir.
  ImGui::SetNextItemSelectionUserData(id);
  const bool clicked = ImGui::Selectable("##satir", r.selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, h));
  ImGui::PopStyleVar();
  const WidgetRect rr = item_rect();
  g_row_layout.row = rr;
  // Uzerinde olma KOSULU satirin DIKDORTGENI, ogenin kendisi degil: ok/goz/kilit
  // dugmeleri satirin ustunde durur ve isaretci onlarin uzerindeyken Selectable'in
  // IsItemHovered'i FALSE doner. Oge durumuna baglansaydi, fare kilide yaklasinca
  // simgeler kaybolur, kaybolunca hover satira doner, simgeler geri gelir —
  // titreyen ve TIKLANAMAYAN bir dugme (olculdu: goz kapisinin goruntusunde
  // kilit hic cizilmemisti).
  const bool hovered = ImGui::IsItemHovered() ||
                       (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
                        ImGui::IsMouseHoveringRect(ImVec2(rr.x0, rr.y0), ImVec2(rr.x1, rr.y1)));
  if (hovered && st) st->hovered_index = id;
  g_row_layout.arrow = g_row_layout.eye = g_row_layout.lock = WidgetRect{};
  const bool dbl = clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  if (clicked && !dbl) {
    res.action = HierarchyAction::Select;
    res.ctrl = ImGui::GetIO().KeyCtrl;
  }
  if (st) {
    // Surukle-birak. Yuk = varlik indeksi. Satirin UZERINE birakmak = cocuk yap;
    // listenin altindaki bos alan (hierarchy_root_drop_zone) = koke tasi.
    // Satirlar ARASINA birakma YOK: varlik sirasi = dizi indeksi, araya birakmak
    // butun indeksleri kaydirirdi (gunluk/blob/secim hepsi etkilenir) — bilincli
    // olarak ertelendi, yerine baglam menusunde "Ebeveynden ayir" var.
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
      st->drag_source = id;
      ImGui::SetDragDropPayload("TULPAR_VARLIK", &id, sizeof id);
      ImGui::TextUnformatted(r.name ? r.name : "");
      ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *pl = ImGui::AcceptDragDropPayload("TULPAR_VARLIK")) {
        int src = -1;
        if (pl->DataSize == (int)sizeof src) std::memcpy(&src, pl->Data, sizeof src);
        if (src >= 0 && src != id) {
          res.action = HierarchyAction::Reparent;
          res.index = src;
          res.target = id;
        }
        st->drag_source = -1;
      }
      ImGui::EndDragDropTarget();
    }
    // Baglam menusu (sag tik). Eylemi DONDURUR, sahneye dokunmaz.
    if (ImGui::BeginPopupContextItem("baglam")) {
      if (ImGui::MenuItem("Yeniden adland\xC4\xB1r", "F2")) {
        st->rename.begin(id, r.name);
        ImGui::CloseCurrentPopup();
      }
      if (ImGui::MenuItem("\xC3\x87o\xC4\x9F" "alt", "Ctrl+D")) res.action = HierarchyAction::Duplicate;
      if (ImGui::MenuItem("Ebeveynden ay\xC4\xB1r")) res.action = HierarchyAction::Detach;
      ImGui::Separator();
      if (ImGui::MenuItem("Sil", "Delete")) res.action = HierarchyAction::Delete;
      ImGui::Separator();
      if (ImGui::MenuItem("Kes", "Ctrl+X")) res.action = HierarchyAction::Cut;
      if (ImGui::MenuItem("Kopyala", "Ctrl+C")) res.action = HierarchyAction::Copy;
      if (ImGui::MenuItem("Yap\xC4\xB1\xC5\x9Ft\xC4\xB1r", "Ctrl+V")) res.action = HierarchyAction::Paste;
      // Menunun SONUNDA: araya eklemek mevcut ogelerin konumunu kaydirir;
      // test_editor_widgets sentetik tiki konumla yapiyor (Sil = 3. oge).
      // PR #7'nin dort ogesi de BUNUN ardinda; eski konumlar yine kaymiyor.
      ImGui::Separator();
      if (ImGui::MenuItem(ICON_MD_SAVE " Prefab olarak kaydet...")) res.action = HierarchyAction::SavePrefab;
      ImGui::Separator();
      if (ImGui::MenuItem(ICON_MD_CENTER_FOCUS_STRONG " Varl\xC4\xB1\xC4\x9F" "a odaklan", "F")) { res.action = HierarchyAction::Focus; res.index = id; }
      if (ImGui::MenuItem(ICON_MD_ADD " Bo\xC5\x9F \xC3\xA7ocuk ekle")) { res.action = HierarchyAction::CreateChild; res.index = id; }
      if (ImGui::MenuItem(r.hidden ? ICON_MD_VISIBILITY " G\xC3\xB6r\xC3\xBCn\xC3\xBCr yap" : ICON_MD_VISIBILITY_OFF " Gizle")) { res.action = HierarchyAction::Visibility; res.index = id; }
      if (ImGui::MenuItem(r.locked ? ICON_MD_LOCK_OPEN " Kilidi a\xC3\xA7" : ICON_MD_LOCK " Kilitle")) { res.action = HierarchyAction::Lock; res.index = id; }
      { // Kapilar icin: menunun GERCEK konumu (ImGui onu goruntu alanina
        // sigdirmak icin kaydirmis olabilir), satir yuksekligi ve ilk ogenin
        // ust kenari. Editor kodu bunlari kullanmaz.
        const ImGuiWindow *pw = ImGui::GetCurrentWindow();
        g_menu_layout.popup = {pw->Pos.x, pw->Pos.y, pw->Pos.x + pw->Size.x, pw->Pos.y + pw->Size.y};
        g_menu_layout.item_h = ImGui::GetFrameHeight();
        g_menu_layout.first_y = pw->Pos.y + pw->WindowPadding.y;
        g_menu_layout.open = true;
      }
      ImGui::EndPopup();
    }
    if (dbl) st->rename.begin(id, r.name); // cift tik: yerinde ad
  }

  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float ty = std::floor(rr.y0 + (rr.y1 - rr.y0 - fs) * 0.5f);
  float x = rr.x0 + s.FramePadding.x + indent;

  // --- acilir ok: yalniz cocugu olanda; sutun genisligi HER ZAMAN ayrilir ki
  //     kardeslerin adlari hizali kalsin.
  if (r.has_children) {
    const char *arrow = r.expanded ? "\xE2\x96\xBE" : "\xE2\x96\xB8"; // ▾ / ▸
    const ImVec2 asz = ImGui::CalcTextSize(arrow);
    dl->AddText(ImVec2(std::floor(x + (arrow_col - asz.x) * 0.5f), ty), tone_u32(Tone::TextDim), arrow);
    if (st) {
      ImGui::SetCursorScreenPos(ImVec2(x, rr.y0));
      if (ImGui::InvisibleButton("##ok", ImVec2(arrow_col, rr.y1 - rr.y0))) {
        res.action = HierarchyAction::Toggle;
        res.index = id;
      }
      g_row_layout.arrow = item_rect();
    }
  }
  x += arrow_col;

  // Tur simgesi: sabit genislikli sutun (adlar hizali kalsin).
  const char *icon;
  Tone it;
  if (r.has_light) { icon = "\xE2\x98\x80"; it = Tone::Warn; }       // ☀
  else if (r.has_model) { icon = "\xE2\x97\x86"; it = Tone::Accent; } // ◆ Accent (Canli Turkuaz)
  else if (r.has_body) { icon = "\xE2\x97\xBC"; it = Tone::AxisZ; }  // ◼ (Mavi)
  else { icon = "\xE2\x97\x8B"; it = Tone::TextDim; }                // ○
  const float icon_col = std::floor(fs * 1.05f);
  const ImVec2 isz = ImGui::CalcTextSize(icon);
  dl->AddText(ImVec2(std::floor(x + (icon_col - isz.x) * 0.5f), ty), tone_u32(it, r.hidden ? 0.45f : 1.0f), icon);
  x += icon_col + s.ItemInnerSpacing.x;

  float right = rr.x1 - s.FramePadding.x;
  // --- gorunurluk + kilit (en sagda). DejaVuSans'ta goz/asma kilit glifi YOK
  //     (olculdu: U+1F441 ve U+1F512 fontta degil), bu yuzden ⊙ gorunur /
  //     ◌ gizli, ⊘ kilitli kullaniliyor. Kilit yalniz KILITLIYKEN ya da fare
  //     satirdayken cizilir: sakin listede gurultu yapmasin.
  if (st) {
    const float bw = std::floor(fs * 1.1f);
    // Iki sutun HER satirda AYRILIR, cizim kosullu olsa da. Yerlesim de kosullu
    // olsaydi fare satira girdiginde sutunlar acilir, ad daralir ve imlecin
    // altindaki dugme KAYARDI (olculdu: goz kapisinin sentetik tiklamasi
    // kilidin uzerine dusuyordu). Yerlesim sabit, gorunurluk degisken.
    ImGui::SetCursorScreenPos(ImVec2(right - bw, rr.y0));
    if (ImGui::InvisibleButton("##kilit", ImVec2(bw, rr.y1 - rr.y0))) { res.action = HierarchyAction::Lock; res.index = id; }
    g_row_layout.lock = item_rect();
    if (r.locked || hovered) {
      const char *g = "\xE2\x8A\x98"; // ⊘
      const ImVec2 gs2 = ImGui::CalcTextSize(g);
      dl->AddText(ImVec2(std::floor(right - bw + (bw - gs2.x) * 0.5f), ty), tone_u32(r.locked ? Tone::Warn : Tone::TextDim, r.locked ? 1.0f : 0.5f), g);
    }
    right -= bw;
    ImGui::SetCursorScreenPos(ImVec2(right - bw, rr.y0));
    if (ImGui::InvisibleButton("##goz", ImVec2(bw, rr.y1 - rr.y0))) { res.action = HierarchyAction::Visibility; res.index = id; }
    g_row_layout.eye = item_rect();
    if (r.hidden || hovered) {
      const char *g = r.hidden ? "\xE2\x97\x8C" : "\xE2\x8A\x99"; // ◌ gizli / ⊙ gorunur
      const ImVec2 gs2 = ImGui::CalcTextSize(g);
      dl->AddText(ImVec2(std::floor(right - bw + (bw - gs2.x) * 0.5f), ty), tone_u32(Tone::TextDim, r.hidden ? 1.0f : 0.5f), g);
    }
    right -= bw + s.ItemInnerSpacing.x;
  }

  // Sag: bilesen glifleri, kucuk ve soluk (◆ model, ☀ isik, ◼ govde, ↻ animasyon).
  char glyphs[32] = {0};
  if (r.has_model) std::strcat(glyphs, "\xE2\x97\x86 ");
  if (r.has_light) std::strcat(glyphs, "\xE2\x98\x80 ");
  if (r.has_body) std::strcat(glyphs, "\xE2\x97\xBC ");
  if (r.has_anim) std::strcat(glyphs, "\xE2\x86\xBB ");
  if (glyphs[0]) {
    glyphs[std::strlen(glyphs) - 1] = 0; // son bosluk
    ImGui::PushFont(nullptr, s.FontSizeBase * 0.78f);
    const ImVec2 gs = ImGui::CalcTextSize(glyphs);
    const float gy = std::floor(rr.y0 + (rr.y1 - rr.y0 - gs.y) * 0.5f);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(right - gs.x, gy), tone_u32(Tone::TextDim, 0.85f), glyphs);
    ImGui::PopFont();
    // Glifler kendi basina anlasilmiyordu (gezinti 2026-11-13): uzerine gelince adlari.
    if (hovered && ImGui::IsMouseHoveringRect(ImVec2(right - gs.x - 2.0f, rr.y0), ImVec2(right + 2.0f, rr.y1))) {
      char tip[128] = {0};
      if (r.has_model) std::strcat(tip, "\xE2\x97\x86 3B model\n");
      if (r.has_light) std::strcat(tip, "\xE2\x98\x80 \xC4\xB1\xC5\x9F\xC4\xB1k\n");
      if (r.has_body) std::strcat(tip, "\xE2\x97\xBC fizik g\xC3\xB6vdesi\n");
      if (r.has_anim) std::strcat(tip, "\xE2\x86\xBB animasyon\n");
      tip[std::strlen(tip) - 1] = 0;
      ImGui::SetTooltip("%s", tip);
    }
    right -= gs.x + s.ItemInnerSpacing.x;
  }

  // Ad: kalan genislige kirp; kirpildiysa tam ad ipucunda. Gizli varlik soluk.
  g_row_layout.text_max_w = right - x;
  g_row_layout.text_x = x;
  editor_ellipsize(r.name ? r.name : "", g_row_layout.text_max_w, g_row_layout.text, sizeof g_row_layout.text);
  g_row_layout.ellipsized = r.name && std::strcmp(g_row_layout.text, r.name) != 0;
  dl->AddText(ImVec2(x, ty), tone_u32(r.hidden ? Tone::TextDim : Tone::Text), g_row_layout.text);
  if (g_row_layout.ellipsized && hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", r.name);
  ImGui::PopID();
  return res;
}
} // namespace

bool hierarchy_row(int id, const HierarchyRow &r) {
  const HierarchyResult res = hierarchy_row_impl(id, r, nullptr);
  return res.action == HierarchyAction::Select;
}
HierarchyResult hierarchy_tree_row(int id, const HierarchyRow &r, HierarchyState *st) { return hierarchy_row_impl(id, r, st); }

HierarchyResult hierarchy_root_drop_zone(HierarchyState *st) {
  HierarchyResult res;
  if (!st) return res;
  const float avail = ImGui::GetContentRegionAvail().y;
  if (avail < 4.0f) return res; // yer yok: hicbir sey cizme (gorunmez oge de yok)
  ImGui::InvisibleButton("##kok_birakma", ImVec2(-FLT_MIN, avail));
  if (ImGui::IsItemHovered() && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseReleased(ImGuiMouseButton_Right))) {
    ImGui::OpenPopup("SahnePanelMenu");
  }
  if (ImGui::BeginDragDropTarget()) {
    // Cerceve: birakilabilir alan GORUNSUN (sessiz hedef kullanilamaz).
    const WidgetRect z = item_rect();
    ImGui::GetWindowDrawList()->AddRect(ImVec2(z.x0, z.y0), ImVec2(z.x1, z.y1), tone_u32(Tone::Accent, 0.6f), ImGui::GetStyle().FrameRounding);
    if (const ImGuiPayload *pl = ImGui::AcceptDragDropPayload("TULPAR_VARLIK")) {
      int src = -1;
      if (pl->DataSize == (int)sizeof src) std::memcpy(&src, pl->Data, sizeof src);
      if (src >= 0) { res.action = HierarchyAction::Detach; res.index = src; }
      st->drag_source = -1;
    }
    ImGui::EndDragDropTarget();
  }
  return res;
}

int hierarchy_toolbar(uint32_t entity_count, bool has_selection) {
  int result = 0;
  const ImGuiStyle &s = ImGui::GetStyle();
  ImGui::PushID("arac");
  const float h = ImGui::GetFrameHeight();
  if (ImGui::Button("+", ImVec2(h, h))) ImGui::OpenPopup("ekle");
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Varlık ekle");
  const WidgetRect b = item_rect();
  ImGui::SetNextWindowPos(ImVec2(b.x0, b.y1 + s.ItemInnerSpacing.y * 0.5f));
  if (ImGui::BeginPopup("ekle")) {
    // Liste artik BURADA yazmiyor: tek dogruluk kaynagi kCreateMenu. Ayni
    // tablo sahne panelinin sag tik menusunu de beslediginde ikisi bir daha
    // birbirinden kayamaz (eskiden ayni liste elle iki kez yazilmisti).
    uint32_t cn = 0;
    const CreateMenuItem *ct = create_menu_items(editor_gelismis(), &cn); // U11 B2: Basit kipte sade agac
    result = create_menu_draw(ct, cn);
    ImGui::EndPopup();
  }
  ImGui::SameLine(0, std::floor(s.ItemInnerSpacing.x * 0.5f));
  ImGui::BeginDisabled(!has_selection);
  if (ImGui::Button("\xE2\x88\x92", ImVec2(h, h))) result = 100; // − sil
  ImGui::EndDisabled();
  if (has_selection && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Seçili varlığı sil (Del)");
  // Sag: sayi, soluk.
  char cnt[40];
  std::snprintf(cnt, sizeof cnt, "%u varlık", entity_count);
  ImGui::SameLine();
  const float tw = ImGui::CalcTextSize(cnt).x;
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  if (right - tw > ImGui::GetCursorScreenPos().x) {
    ImGui::SetCursorScreenPos(ImVec2(right - tw, ImGui::GetCursorScreenPos().y));
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::TextDim));
    ImGui::TextUnformatted(cnt);
    ImGui::PopStyleColor();
  } else {
    ImGui::NewLine();
  }
  ImGui::PopID();
  return result;
}

void hierarchy_empty(const char *hint) { centered_hint(hint); }

// =============================================================================
// Son yerlesim (kapilar)
// =============================================================================

const HierarchyMenuLayout &hierarchy_menu_last_layout() { return g_menu_layout; }
const PropVec3Layout &prop_vec3_last_layout() { return g_vec3_layout; }
const ComponentHeaderLayout &component_header_last_layout() { return g_hdr_layout; }
const HierarchyRowLayout &hierarchy_row_last_layout() { return g_row_layout; }
const WidgetRect &prop_last_rect() { return g_last_prop; }
const WidgetRect &prop_trailing_last_rect() { return g_trailing_rect; }
const WidgetRect &prop_trailing_slot_last_rect() { return g_slot_rect; }

} // namespace tulpar::engine::app
