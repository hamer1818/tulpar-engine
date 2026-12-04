#include "app/editor_ui.hpp"
#include "content/primitives.hpp"
#include "platform/process.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <dirent.h>

#include <stb_image_write.h>

#include "platform/fs_ops.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <IconsMaterialDesign.h>
#include <imgui.h>
#include <imnodes.h>
#include <imgui_impl_vulkan.h>
#include <ImGuizmo.h>

#include <imgui_internal.h> // ErrorCallback: ImGui'nin kurtarilabilir kullanici hatalari

namespace tulpar::engine::app {

uint32_t g_imgui_errors = 0; // bkz. ErrorCallback (init icinde)

namespace {
struct LoaderCtx {
  rhi::VkApi *api;
  VkInstance instance;
};
// ImGui'nin tablosu WSI fonksiyonlarini da ister (vkCreateSwapchainKHR...); yuzey
// uzantisi olmayan instance'ta (headless, testler) bunlar null gelir ve yukleme
// basarisiz olur. Yalniz ImGui_ImplVulkanH_* yardimcilari kullanir; biz kullanmiyoruz.
// Null yerine SESLI cokme stub'u verilir: yanlislikla cagrilirsa adiyla durur.
void missing_vk_function() { std::fprintf(stderr, "[editor-ui] bu instance'ta olmayan Vulkan fonksiyonu cagrildi (WSI?)\n"); std::abort(); }
PFN_vkVoidFunction imgui_loader(const char *name, void *user) {
  LoaderCtx *c = static_cast<LoaderCtx *>(user);
  PFN_vkVoidFunction f = c->api->vkGetInstanceProcAddr(c->instance, name);
  if (!f) f = (PFN_vkVoidFunction)missing_vk_function;
  return f;
}
void check_vk(VkResult r) {
  if (r != VK_SUCCESS) std::fprintf(stderr, "[editor-ui] vulkan hatasi %d\n", (int)r);
}
// GLFW tus kodu -> ImGuiKey. Metin duzenlemenin (Insert/PageUp/keypad) ve
// kisayol yakalamanin (F1..F12, noktalama) ihtiyaci olan HER tus burada olmali:
// eslenmeyen tus ImGui icin HIC BASILMAMIS gibidir, tus kutusunda sessizce
// calismaz. Not: kod noktasi metni AddInputCharacter'dan ayri gelir.
ImGuiKey map_key(int k) {
  if (k >= GLFW_KEY_A && k <= GLFW_KEY_Z) return (ImGuiKey)(ImGuiKey_A + (k - GLFW_KEY_A));
  if (k >= GLFW_KEY_0 && k <= GLFW_KEY_9) return (ImGuiKey)(ImGuiKey_0 + (k - GLFW_KEY_0));
  if (k >= GLFW_KEY_F1 && k <= GLFW_KEY_F12) return (ImGuiKey)(ImGuiKey_F1 + (k - GLFW_KEY_F1));
  if (k >= GLFW_KEY_KP_0 && k <= GLFW_KEY_KP_9) return (ImGuiKey)(ImGuiKey_Keypad0 + (k - GLFW_KEY_KP_0));
  switch (k) {
  case GLFW_KEY_TAB: return ImGuiKey_Tab;
  case GLFW_KEY_LEFT: return ImGuiKey_LeftArrow;
  case GLFW_KEY_RIGHT: return ImGuiKey_RightArrow;
  case GLFW_KEY_UP: return ImGuiKey_UpArrow;
  case GLFW_KEY_DOWN: return ImGuiKey_DownArrow;
  case GLFW_KEY_PAGE_UP: return ImGuiKey_PageUp;
  case GLFW_KEY_PAGE_DOWN: return ImGuiKey_PageDown;
  case GLFW_KEY_HOME: return ImGuiKey_Home;
  case GLFW_KEY_END: return ImGuiKey_End;
  case GLFW_KEY_INSERT: return ImGuiKey_Insert;
  case GLFW_KEY_DELETE: return ImGuiKey_Delete;
  case GLFW_KEY_BACKSPACE: return ImGuiKey_Backspace;
  case GLFW_KEY_SPACE: return ImGuiKey_Space;
  case GLFW_KEY_ENTER: return ImGuiKey_Enter;
  case GLFW_KEY_ESCAPE: return ImGuiKey_Escape;
  case GLFW_KEY_APOSTROPHE: return ImGuiKey_Apostrophe;
  case GLFW_KEY_COMMA: return ImGuiKey_Comma;
  case GLFW_KEY_MINUS: return ImGuiKey_Minus;
  case GLFW_KEY_PERIOD: return ImGuiKey_Period;
  case GLFW_KEY_SLASH: return ImGuiKey_Slash;
  case GLFW_KEY_SEMICOLON: return ImGuiKey_Semicolon;
  case GLFW_KEY_EQUAL: return ImGuiKey_Equal;
  case GLFW_KEY_LEFT_BRACKET: return ImGuiKey_LeftBracket;
  case GLFW_KEY_BACKSLASH: return ImGuiKey_Backslash;
  case GLFW_KEY_RIGHT_BRACKET: return ImGuiKey_RightBracket;
  case GLFW_KEY_GRAVE_ACCENT: return ImGuiKey_GraveAccent;
  case GLFW_KEY_CAPS_LOCK: return ImGuiKey_CapsLock;
  case GLFW_KEY_SCROLL_LOCK: return ImGuiKey_ScrollLock;
  case GLFW_KEY_NUM_LOCK: return ImGuiKey_NumLock;
  case GLFW_KEY_PRINT_SCREEN: return ImGuiKey_PrintScreen;
  case GLFW_KEY_PAUSE: return ImGuiKey_Pause;
  case GLFW_KEY_KP_DECIMAL: return ImGuiKey_KeypadDecimal;
  case GLFW_KEY_KP_DIVIDE: return ImGuiKey_KeypadDivide;
  case GLFW_KEY_KP_MULTIPLY: return ImGuiKey_KeypadMultiply;
  case GLFW_KEY_KP_SUBTRACT: return ImGuiKey_KeypadSubtract;
  case GLFW_KEY_KP_ADD: return ImGuiKey_KeypadAdd;
  case GLFW_KEY_KP_ENTER: return ImGuiKey_KeypadEnter;
  case GLFW_KEY_KP_EQUAL: return ImGuiKey_KeypadEqual;
  case GLFW_KEY_LEFT_CONTROL: return ImGuiKey_LeftCtrl;
  case GLFW_KEY_RIGHT_CONTROL: return ImGuiKey_RightCtrl;
  case GLFW_KEY_LEFT_SHIFT: return ImGuiKey_LeftShift;
  case GLFW_KEY_RIGHT_SHIFT: return ImGuiKey_RightShift;
  case GLFW_KEY_LEFT_ALT: return ImGuiKey_LeftAlt;
  case GLFW_KEY_RIGHT_ALT: return ImGuiKey_RightAlt;
  case GLFW_KEY_LEFT_SUPER: return ImGuiKey_LeftSuper;
  case GLFW_KEY_RIGHT_SUPER: return ImGuiKey_RightSuper;
  case GLFW_KEY_MENU: return ImGuiKey_Menu;
  default: return ImGuiKey_None;
  }
}

// ===========================================================================
// TULPAR KOYU — editor paleti
// ===========================================================================
// Isimli sabitler; ImGuiCol_* girdilerinin TAMAMI bunlardan turer, tabloda
// baska ham renk yok. Tam sozlesme: docs/engine/EDITOR-TASARIM.md
//
// KIMLIK: notrler SICAK komur (R > G > B, bir-iki kademe). UE5, Unity ve
// Godot'un UCU DE soguk mavi-gri + mavi vurguda duruyor; oraya benzemek hem
// kopya riskine yaklasmak hem kendi kimligini silmek olurdu. Sicak notr +
// turkuaz vurgu bu ucuyle karismaz ve 3B goruntudeki soguk gokyuzu / sicak
// gunes tonlariyla da carpismaz.
//
// YUZEY ALTI KADEME, her biri oncekinden ~%35 acik:
//   void < sunken(girdi) < panel < raised(baslik) < control(dugme) < control_hi
// Kural tek cumle: GIRDI COKER, DUGME KABARIR, panel arada durur.
constexpr ImVec4 rgb(int r, int g, int b, float a = 1.0f) {
  return ImVec4((float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, a);
}
constexpr ImVec4 fade(ImVec4 c, float a) { return ImVec4(c.x, c.y, c.z, a); }

// U11 C6: palet bir YAPI; iki tema (koyu = eski sabitlerin BAYT AYNISI, acik = yeni). theme_colors ve editor_tone
// ETKIN paleti okur; Tercihler > Tema degistirir. Elle yazilmis birkac durum rengi (uzerine gelme, basili...) de
// palete girdi: acik temada koyu sabit kalsalardi okunmazdi.
struct Palet {
  ImVec4 bg0, input, bg1, bg2, bg3, bg4, line, text, text_dim, text_mute, accent, accent_hi, accent_lo, select, warn, white,
      axis_x, axis_y, axis_z, ok, err;
  ImVec4 frame_hover, button_active, scroll_active, slider_grab, row_alt;
};
constexpr Palet kKoyu = {
    rgb(0x10, 0x11, 0x14), // bg0: void: derin obsidyen boslugu, dok arasi
    rgb(0x15, 0x16, 0x1A), // input: sunken: cokuk girdi kuyusu, arama
    rgb(0x1A, 0x1C, 0x22), // bg1: panel: ana slate panel zemini
    rgb(0x22, 0x25, 0x2D), // bg2: raised: kartlar, sekme cubuklari, baslik bandi
    rgb(0x2B, 0x2E, 0x38), // bg3: control: modern notr dugmeler
    rgb(0x38, 0x3D, 0x4A), // bg4: control_hi: uzerine gelince
    rgb(0x28, 0x2C, 0x36), // line: 1px ayirac ve cerceve
    rgb(0xF1, 0xF3, 0xF7), // text
    rgb(0x94, 0x9D, 0xAB), // text_dim: etiket, ikincil bilgi
    rgb(0x56, 0x5D, 0x6B), // text_mute: pasif, ipucu, yer tutucu
    rgb(0x25, 0x63, 0xEB), // accent (kobalt)
    rgb(0x38, 0xBD, 0xF8), // accent_hi: imlec, tik, baglanti
    rgb(0x1D, 0x4E, 0xD8), // accent_lo: basili tutamak
    rgb(0x1E, 0x29, 0x3B), // select: liste/agac secim seridi
    rgb(0xF5, 0x9E, 0x0B), // warn
    rgb(0xFF, 0xFF, 0xFF), // white: yalniz saydam katmanlar icin
    rgb(0xEF, 0x44, 0x44), rgb(0x22, 0xC5, 0x5E), rgb(0x3B, 0x82, 0xF6), // eksenler
    rgb(0x10, 0xB9, 0x81), rgb(0xEF, 0x44, 0x44), // ok / err
    rgb(0x17, 0x16, 0x15), rgb(0x28, 0x28, 0x28), rgb(0x4A, 0x47, 0x43), rgb(0x56, 0x52, 0x4E), // durum renkleri
    rgb(0xFF, 0xFF, 0xFF, 0.025f), // satir ardisik zemini
};
// Acik tema: ayni kademe kurali tersine — panel acik gri, girdi BEYAZ (alan olarak okunur), dugme panelden bir ton
// koyu; vurgu ve durum renkleri acik zeminde okunsun diye koyulastirildi (karsitlik tests/test_editor_widgets.cpp).
constexpr Palet kAcik = {
    rgb(0xC9, 0xCE, 0xD6), // bg0: dok arasi / sekme seridi
    rgb(0xFA, 0xFB, 0xFC), // input
    rgb(0xE6, 0xE9, 0xEE), // bg1: panel
    rgb(0xF2, 0xF4, 0xF7), // bg2: kart / acilir pencere
    rgb(0xD6, 0xDB, 0xE2), // bg3: dugme
    rgb(0xC8, 0xCE, 0xD8), // bg4: dugme uzerine gelme
    rgb(0xB8, 0xBF, 0xCA), // line
    rgb(0x15, 0x19, 0x21), // text
    rgb(0x44, 0x4C, 0x59), // text_dim
    rgb(0x67, 0x70, 0x7E), // text_mute
    rgb(0x25, 0x63, 0xEB), // accent
    rgb(0x1A, 0x56, 0xC4), // accent_hi (acik zeminde koyu)
    rgb(0x1E, 0x40, 0xAF), // accent_lo
    rgb(0xC6, 0xD7, 0xF5), // select
    rgb(0xA1, 0x4A, 0x06), // warn (koyu kehribar)
    rgb(0xFF, 0xFF, 0xFF), // white
    rgb(0xD0, 0x22, 0x22), rgb(0x15, 0x80, 0x3D), rgb(0x25, 0x63, 0xEB), // eksenler
    rgb(0x04, 0x78, 0x57), rgb(0xB9, 0x1C, 0x1C), // ok / err
    rgb(0xF0, 0xF3, 0xF7), rgb(0xBC, 0xC3, 0xCE), rgb(0x8E, 0x97, 0xA5), rgb(0x9A, 0xA3, 0xB0),
    rgb(0x00, 0x00, 0x00, 0.03f),
};
const Palet *g_palet = &kKoyu;
bool g_theme_srgb = false; // son editor_apply_theme'in srgb_target'i (editor_tone bunu izler)

// sRGB (8-bit yazarken kastettigimiz deger) -> dogrusal. Alfa CEVRILMEZ.
float srgb_to_linear_ch(float c) {
  return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// Olculer: OLCEKSIZ taban. ScaleAllSizes bunlari scale ile carpar.
void theme_sizes(ImGuiStyle &s) {
  s.WindowPadding = ImVec2(9, 9);
  s.FramePadding = ImVec2(8, 4.5f);
  s.ItemSpacing = ImVec2(8, 5.5f);
  s.ItemInnerSpacing = ImVec2(6, 4.0f);
  s.CellPadding = ImVec2(8, 4.5f);
  s.TouchExtraPadding = ImVec2(0, 0);
  s.IndentSpacing = 16.0f;
  s.ScrollbarSize = 13.0f;
  s.GrabMinSize = 12.0f;
  s.WindowMinSize = ImVec2(180, 72);
  s.WindowBorderSize = 1.0f;
  s.ChildBorderSize = 1.0f;
  s.PopupBorderSize = 1.0f;
  s.FrameBorderSize = 1.0f;   // O3DE/UE5: Cerceve cizgisi dugme ve girdileri netlestirir
  s.TabBorderSize = 0.0f;
  s.TabBarBorderSize = 1.0f;
  s.TabBarOverlineSize = 2.5f; // secili sekmenin uzerinde belirgin vurgu cizgisi
  s.DockingSeparatorSize = 2.0f;
  s.SeparatorTextBorderSize = 1.0f;
  s.SeparatorTextPadding = ImVec2(16, 6);
  // O3DE & Prowl Game Engine esintili sik mikro-yuvarlaklik (5px)
  s.WindowRounding = 0.0f; // doklanmis panel: kare
  s.ChildRounding = 6.0f;
  s.PopupRounding = 6.0f;
  s.FrameRounding = 5.0f;  // dugmeler, girdi kutulari, sliderlar yuvarlak
  s.GrabRounding = 5.0f;
  s.TabRounding = 5.0f;    // sekmeler yuvarlak
  s.ScrollbarRounding = 6.0f;
  s.WindowTitleAlign = ImVec2(0.0f, 0.5f);
  s.WindowMenuButtonPosition = ImGuiDir_None;
  s.ColorButtonPosition = ImGuiDir_Right;
  s.ButtonTextAlign = ImVec2(0.5f, 0.5f);
  s.SelectableTextAlign = ImVec2(0.0f, 0.5f);
  s.SeparatorTextAlign = ImVec2(0.0f, 0.5f);
  s.AntiAliasedLines = true;
  // AntiAliasedLinesUseTex: ImGui 1.93'te kalkti — yeni cizgi yolu HER ZAMAN doku kullaniyor (eskiden true veriyorduk).
  s.AntiAliasedFill = true;
  s.CircleTessellationMaxError = 0.20f;
}

// Renkler: palet -> ImGuiCol_*. Alfa'li girdilerde ZEMIN degil KATMAN kullanilir
// (fade), boylece pencere uzerinde de dok uzerinde de ayni okunur.
void theme_colors(ImGuiStyle &s) {
  ImVec4 *c = s.Colors;
  const Palet &P = *g_palet;
  c[ImGuiCol_Text] = P.text;
  c[ImGuiCol_TextDisabled] = P.text_mute;
  c[ImGuiCol_WindowBg] = P.bg1;
  c[ImGuiCol_ChildBg] = fade(P.bg0, 0.0f); // saydam: cocuk alan pencereyi bozmasin
  // Opak: 0.98 alfada menu/acilir pencere altindaki arac cubugu yazilari HAYALET gibi okunuyordu
  // (arayuz surucusunun ilk ekran goruntusunde, 2026-11-06: Dosya menusu altinda "Oynat", "Tasi"
  // seciliyordu; parlak metin ~%7 sizdi — karisim dogrusal uzayda, goruntu sRGB).
  c[ImGuiCol_PopupBg] = P.bg2;
  c[ImGuiCol_Border] = P.line;
  c[ImGuiCol_BorderShadow] = fade(P.bg0, 0.0f);
  // Girdi alani COKUK (panelden koyu), dugme KABARIK (panelden acik).
  c[ImGuiCol_FrameBg] = P.input;
  c[ImGuiCol_FrameBgHovered] = P.frame_hover;
  c[ImGuiCol_FrameBgActive] = P.bg0; // yazarken daha da coker
  c[ImGuiCol_InputTextCursor] = P.accent_hi;
  // Baslik / dock sekme SERIDI: odakli ya da degil, hep en dip ton. Odak
  // sekmenin ustundeki cizgiyle (overline) gosterilir; serit rengi degisince
  // (eski: aktif Bg2) odakli panelin sekme cubugu icerikten daha acik kaliyor ve
  // pasif sekme seridin icinde kayboluyordu (Unity/Unreal: serit hep koyu).
  c[ImGuiCol_TitleBg] = P.bg0;
  c[ImGuiCol_TitleBgActive] = P.bg0;
  c[ImGuiCol_TitleBgCollapsed] = fade(P.bg0, 0.75f);
  c[ImGuiCol_MenuBarBg] = P.bg0;
  c[ImGuiCol_ScrollbarBg] = fade(P.bg0, 0.55f);
  c[ImGuiCol_ScrollbarGrab] = P.bg3;
  c[ImGuiCol_ScrollbarGrabHovered] = P.bg4;
  c[ImGuiCol_ScrollbarGrabActive] = P.scroll_active; // vurgu DEGIL: notr kalsin
  c[ImGuiCol_CheckMark] = P.accent_hi;
  c[ImGuiCol_CheckboxSelectedBg] = fade(P.accent, 0.30f);
  c[ImGuiCol_SliderGrab] = P.slider_grab;
  c[ImGuiCol_SliderGrabActive] = P.accent;
  c[ImGuiCol_Button] = P.bg3;
  c[ImGuiCol_ButtonHovered] = P.bg4;
  c[ImGuiCol_ButtonActive] = P.button_active; // basilinca ICERI goker
  // Liste/agac secimi: UE5'te secim DOYGUN DEGIL -- sakin bir mavi-gri seritle
  // gosterilir, yazi okunur kalir. Doygun dolgu satiri "secili" degil
  // "uyarilmis" gosterir ve uzun listede goz yorar.
  c[ImGuiCol_Header] = P.select;
  c[ImGuiCol_HeaderHovered] = P.bg2; // uzerine gelme: yuzey BIR kademe yukari
  c[ImGuiCol_HeaderActive] = P.accent_lo;
  // Panel ayiraci UE5'te ACIK degil KOYU bir cizgidir: paneller birbirinden
  // "isikla" degil "bosluk"la ayrilir.
  c[ImGuiCol_Separator] = P.bg0;
  c[ImGuiCol_SeparatorHovered] = P.accent_lo;
  c[ImGuiCol_SeparatorActive] = P.accent;
  c[ImGuiCol_ResizeGrip] = fade(P.line, 0.55f);
  c[ImGuiCol_ResizeGripHovered] = P.accent_lo;
  c[ImGuiCol_ResizeGripActive] = P.accent;
  // Sekmeler: pasif sekme seritle AYNI (yalniz yazi), secili sekme pencere
  // zeminiyle BIRLESIR (odakli/odaksiz fark etmez — Unity'de de panel odagini
  // sekmenin rengi degil ustundeki cizgi soyler), ustunde bir ton acik.
  c[ImGuiCol_Tab] = P.bg0;
  c[ImGuiCol_TabHovered] = P.bg2;
  c[ImGuiCol_TabSelected] = P.bg1;
  c[ImGuiCol_TabSelectedOverline] = P.accent;
  c[ImGuiCol_TabDimmed] = P.bg0;
  c[ImGuiCol_TabDimmedSelected] = P.bg1;
  c[ImGuiCol_TabDimmedSelectedOverline] = fade(P.text_dim, 0.45f);
  c[ImGuiCol_DockingPreview] = fade(P.accent, 0.35f);
  c[ImGuiCol_DockingEmptyBg] = P.bg0;
  c[ImGuiCol_PlotLines] = P.text_dim;
  c[ImGuiCol_PlotLinesHovered] = P.accent_hi;
  c[ImGuiCol_PlotHistogram] = P.accent;
  c[ImGuiCol_PlotHistogramHovered] = P.accent_hi;
  c[ImGuiCol_TableHeaderBg] = P.bg2;
  c[ImGuiCol_TableBorderStrong] = P.line;
  c[ImGuiCol_TableBorderLight] = fade(P.line, 0.5f);
  c[ImGuiCol_TableRowBg] = fade(P.bg0, 0.0f);
  c[ImGuiCol_TableRowBgAlt] = P.row_alt;
  c[ImGuiCol_TextLink] = P.accent_hi;
  c[ImGuiCol_TextSelectedBg] = fade(P.accent, 0.35f);
  c[ImGuiCol_TreeLines] = fade(P.line, 0.7f);
  c[ImGuiCol_DragDropTarget] = P.warn;
  c[ImGuiCol_DragDropTargetBg] = fade(P.warn, 0.15f);
  c[ImGuiCol_UnsavedMarker] = P.warn;
  c[ImGuiCol_NavCursor] = P.accent_hi;
  c[ImGuiCol_NavWindowingHighlight] = fade(P.white, 0.70f);
  c[ImGuiCol_NavWindowingDimBg] = fade(P.bg0, 0.55f);
  c[ImGuiCol_ModalWindowDimBg] = fade(P.bg0, 0.70f);
}
} // namespace

uint32_t editor_ui_imgui_errors() { return g_imgui_errors; }
void editor_ui_reset_imgui_errors() { g_imgui_errors = 0; }

void editor_apply_theme(float scale, bool srgb_target) {
  if (!ImGui::GetCurrentContext()) return;
  if (!(scale > 0.0f)) scale = 1.0f; // NaN de buraya duser
  if (scale < 0.5f) scale = 0.5f;
  if (scale > 4.0f) scale = 4.0f;
  // SIFIRDAN kur: ImGuiStyle() olculeri tabana dondurur (_MainScale dahil), yoksa
  // ust uste ScaleAllSizes cagrilari olcegi BIRIKTIRIR (olculer trunc'la buyur).
  ImGuiStyle &s = ImGui::GetStyle();
  s = ImGuiStyle();
  theme_sizes(s);
  theme_colors(s);
  s.ScaleAllSizes(scale); // yazi DISINDAKI her sey (bosluk, yuvarlaklik, kalinlik)
  g_theme_srgb = srgb_target;
  if (srgb_target)
    for (int i = 0; i < ImGuiCol_COUNT; i++) {
      s.Colors[i].x = srgb_to_linear_ch(s.Colors[i].x);
      s.Colors[i].y = srgb_to_linear_ch(s.Colors[i].y);
      s.Colors[i].z = srgb_to_linear_ch(s.Colors[i].z);
    }
}


// --- Tipografi olcegi --------------------------------------------------------
// ImGui 1.92: PushFont(NULL, px) yalniz BOYUTU degistirir, yuzu korur.
// Carpanlar tabandan (FontSizeBase) turer ki DPI olcegi kendiliginden gecsin.
void push_text_size(TextSize t) {
  if (!ImGui::GetCurrentContext()) return;
  const float base = ImGui::GetStyle().FontSizeBase;
  if (!(base > 0.0f)) { ImGui::PushFont(nullptr, 0.0f); return; } // 0 = degisme
  float f = 1.0f;
  if (t == TextSize::Sm) f = 11.0f / 13.0f;
  else if (t == TextSize::Lg) f = 15.0f / 13.0f;
  ImGui::PushFont(nullptr, base * f);
}
void pop_text_size() {
  if (!ImGui::GetCurrentContext()) return;
  ImGui::PopFont();
}

uint32_t editor_koyu_murekkep(float alfa) {
  float c[4];
  const Palet *k = g_palet;
  g_palet = &kKoyu;
  editor_tone(Tone::Bg0, c);
  g_palet = k;
  return ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], c[3] * alfa));
}
void editor_tema_ayarla(int tema) { g_palet = tema == 1 ? &kAcik : &kKoyu; }
int editor_tema() { return g_palet == &kAcik ? 1 : 0; }
void editor_tema_tonu(int tema, Tone t, float out[4]) {
  const Palet *k = g_palet;
  g_palet = tema == 1 ? &kAcik : &kKoyu;
  const bool srgb = g_theme_srgb;
  g_theme_srgb = false; // ham sRGB (karsitlik hesabi)
  editor_tone(t, out);
  g_theme_srgb = srgb;
  g_palet = k;
}

void editor_tone(Tone t, float out[4]) {
  // SIRA, Tone enum'uyla BIREBIR aynidir; biri degisirse digeri de degismeli.
  const Palet &P = *g_palet;
  const ImVec4 kTable[(int)Tone::Count] = {
      P.bg0,       P.bg1,       P.bg2,  P.bg3,   P.bg4,    P.line,   P.text, P.text_dim, P.accent,
      P.accent_hi, P.accent_lo, P.warn, P.white, P.axis_x, P.axis_y, P.axis_z, P.ok,     P.err, P.input,
      P.text_mute, P.select};
  static_assert((int)Tone::Count == 21, "Tone enum ile kTable AYRISTI");
  const ImVec4 c = (int)t < (int)Tone::Count ? kTable[(int)t] : P.text; // enum tabani uint8_t: negatif olamaz
  out[0] = g_theme_srgb ? srgb_to_linear_ch(c.x) : c.x;
  out[1] = g_theme_srgb ? srgb_to_linear_ch(c.y) : c.y;
  out[2] = g_theme_srgb ? srgb_to_linear_ch(c.z) : c.z;
  out[3] = c.w;
}

void (*g_editor_kisaltma_kanca)(const char *orijinal) = nullptr;

uint32_t editor_ellipsize(const char *s, float max_w, char *out, uint32_t cap) {
  if (!out || cap == 0) return 0;
  out[0] = 0;
  if (!s) return 0;
  uint32_t n = (uint32_t)std::strlen(s);
  // Arayuz dili: kisaltma CEVRILMIS metin uzerinde yapilmali; yoksa Ingilizce arayuzde Turkce bir on ek
  // ("Bloom siddet…") cizilirdi (eksik-metin turu, 2026-11-13).
  char cevrilmis[1024];
  if (GImGuiTulparCeviri && n > 0 && n < sizeof cevrilmis - 8) {
    const char *ts = nullptr;
    const char *tb = GImGuiTulparCeviri(s, s + n, &ts);
    if (tb != s && (uint32_t)(ts - tb) < sizeof cevrilmis) {
      std::memcpy(cevrilmis, tb, (size_t)(ts - tb));
      cevrilmis[ts - tb] = 0;
      s = cevrilmis;
      n = (uint32_t)(ts - tb);
    }
  }
  if (!ImGui::GetCurrentContext() || ImGui::CalcTextSize(s).x <= max_w) {
    const uint32_t m = n < cap - 1 ? n : cap - 1;
    std::memcpy(out, s, m);
    out[m] = 0;
    return m;
  }
  static const char kDots[] = "\xE2\x80\xA6"; // U+2026
  const float dots_w = ImGui::CalcTextSize(kDots).x;
  // Sondan geri: UTF-8 devam baytlarini (10xxxxxx) atlayarak on-ek kisalt.
  uint32_t m = n;
  while (m > 0) {
    m--;
    while (m > 0 && ((unsigned char)s[m] & 0xC0) == 0x80) m--;
    if (ImGui::CalcTextSize(s, s + m).x + dots_w <= max_w) break;
  }
  if (m + 3 >= cap) m = cap > 4 ? cap - 4 : 0;
  std::memcpy(out, s, m);
  std::memcpy(out + m, kDots, 3);
  out[m + 3] = 0;
  if (g_editor_kisaltma_kanca) g_editor_kisaltma_kanca(s);
  return m + 3;
}

bool EditorUi::init(rhi::Device &dev, VkRenderPass rp, uint32_t subpass, uint32_t image_count, const char *font_ttf, float font_px,
                    float ui_scale, bool srgb_target, const char *icon_ttf) {
  dev_ = &dev;
  static LoaderCtx lc;
  lc.api = &dev.api();
  lc.instance = dev.instance();
  if (!ImGui_ImplVulkan_LoadFunctions(dev.caps().api_version, imgui_loader, &lc)) {
    std::snprintf(err_, sizeof err_, "ImGui Vulkan fonksiyonlari yuklenemedi");
    return false;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  // ImGui KURTARILABILIR kullanici hatalarini (dengesiz Begin/End, fazladan
  // PopStyleVar, ...) stdout'a basip devam eder. Basmak KAPI DEGILDIR: bir
  // artik ImGui::End() her karede "Calling End() too many times!" yazdigi
  // halde hicbir sey kizarmadi ve o haliyle v0.1.0'a girdi (2026-09-20).
  // Artik sayiyoruz; sayaci editor_ui_imgui_errors() veriyor ve hem
  // penceresiz kosum hem test onu SIFIR bekliyor.
  ImGui::GetCurrentContext()->ErrorCallback =
      [](ImGuiContext *, void *, const char *msg) {
        g_imgui_errors++;
        std::fprintf(stderr, "[editor-ui] ImGui kullanici hatasi: %s\n", msg ? msg : "(bos)");
      };
  ImNodes::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  // Kendi imgui.ini'sini YAZMAZ: duzen kaliciligi editorun kendi belirlenimli
  // dosyasinin isi (ImGui'nin ini'si karenin yan etkisi olarak yazilir, headless
  // kosumda dosya birakir ve iki kosumu ayni yapmaz).
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.BackendPlatformName = "tulpar-window";
  // Klavye gezinmesi acik; AMA WantCaptureKeyboard'u ele GECIRMEDEN.
  // ConfigNavCaptureKeyboard varsayilani true'dur ve io.NavActive (= gezinme
  // acik + odakli bir ImGui penceresi var) oldugu anda WantCaptureKeyboard'u
  // true yapar. Editorde her zaman odakli bir pencere vardir, yani bayrak
  // SURESIZ true kalir ve ham tus kisayollari (T/R/S gizmo kipi) bir daha
  // hic calismazdi. False yapinca bayrak eski anlamina doner: "ImGui gercekten
  // bir ogeyi tutuyor" (metin kutusu / surukleme / kipli pencere).
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  // DOCKING: panellerin kullanici tarafindan surukleyip yeniden duzenlenebilmesi
  // (Unity/Godot/Blender'in dordunde de var). Vendored ImGui docking dalinda.
  // ⚠ ViewportsEnable ACILMIYOR: platform backend'imiz yok, bayrak set edilirse
  // ImGui_ImplVulkan WSI cagrisina gidip abort-stub'i tetikler.
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.ConfigNavCaptureKeyboard = false;
  // Pencere yalniz BASLIGINDAN surukleniyor: bos zemine tiklamak pencereyi
  // kaydirmaz. 3B'ye gecen kazara surukleme sinifini bastan siler.
  io.ConfigWindowsMoveFromTitleBarOnly = true;
  io.ConfigDragClickToInputText = true; // kaydiraca tiklayip deger yazma
  font_px_ = font_px > 8.0f ? font_px : 0.0f; // 0 = ImGui varsayilan boyutu
  if (font_ttf && *font_ttf) {
    FILE *f = std::fopen(font_ttf, "rb");
    if (f) {
      std::fclose(f);
      const float px = font_px > 8.0f ? font_px : 18.0f;
      io.Fonts->AddFontFromFileTTF(font_ttf, px);
      font_px_ = px;
      // --- Ikon fontu AYNI atlasa birlestirilir ----------------------------
      // MergeMode: ikinci font ayri bir ImFont DEGIL, oncekinin devamidir --
      // yani "ICON_MD_SAVE Kaydet" tek bir Text() cagrisinda yazilabilir,
      // PushFont/PopFont gerekmez. Her ImGui tabanli editorun yaptigi sey.
      //
      // ImGui 1.92'de GlyphRanges *LEGACY* (imgui.h:3759): glifler talep
      // uzerine yuklenir, bu yuzden klasik "aralik tablosu" tarifine gerek
      // yok. GlyphMinAdvanceX ikonlari tek genislige oturtur (etiketler
      // hizali kalsin); GlyphOffset.y ikonu metin taban cizgisine indirir --
      // ikon fontlarinin kutusu metin fontundan farkli oturur.
      if (icon_ttf && *icon_ttf) {
        FILE *g = std::fopen(icon_ttf, "rb");
        if (g) {
          std::fclose(g);
          ImFontConfig cfg;
          cfg.MergeMode = true;
          cfg.PixelSnapH = true;
          cfg.GlyphMinAdvanceX = px;          // tek genislik: ikonlar sutun gibi hizalanir
          cfg.GlyphOffset = ImVec2(0.0f, 3.0f); // taban cizgisine indir (17 px metinde olculdu)
          icons_ok_ = io.Fonts->AddFontFromFileTTF(icon_ttf, px, &cfg) != nullptr;
        }
      }
    }
  }
  srgb_target_ = srgb_target;
  ui_scale_ = 1.0f;
  set_ui_scale(ui_scale); // temayi da uygular
  ImGui_ImplVulkan_InitInfo ii{};
  ii.ApiVersion = dev.caps().api_version;
  ii.Instance = dev.instance();
  ii.PhysicalDevice = dev.physical();
  ii.Device = dev.handle();
  ii.QueueFamily = dev.queue_family();
  ii.Queue = dev.queue();
  ii.DescriptorPoolSize = 32; // dahili havuz (font atlasi + kullanici dokulari)
  ii.MinImageCount = image_count < 2 ? 2 : image_count;
  ii.ImageCount = ii.MinImageCount;
  ii.PipelineInfoMain.RenderPass = rp;
  ii.PipelineInfoMain.Subpass = subpass;
  ii.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  ii.CheckVkResultFn = check_vk;
  ii.MinAllocationSize = 1024 * 1024; // BestPractices: kucuk ayirma uyarisi yok
  if (!ImGui_ImplVulkan_Init(&ii)) {
    std::snprintf(err_, sizeof err_, "ImGui_ImplVulkan_Init basarisiz");
    ImNodes::DestroyContext();
    ImGui::DestroyContext();
    return false;
  }
  ok_ = true;
  return true;
}

void EditorUi::shutdown() {
  if (!ok_) return;
  dev_->api().vkDeviceWaitIdle(dev_->handle());
  ImGui_ImplVulkan_Shutdown();
  ImNodes::DestroyContext();
  ImGui::DestroyContext();
  ok_ = false;
}

void EditorUi::set_ui_scale(float s) {
  if (!(s > 0.0f)) s = 1.0f;
  if (s < 0.5f) s = 0.5f;
  if (s > 4.0f) s = 4.0f;
  ui_scale_ = s;
  if (!ImGui::GetCurrentContext()) return;
  editor_apply_theme(s, srgb_target_);
  // Yazi: 1.92'de yazi tipi boyutu DINAMIK (istenen boyutta yeniden pisirilir).
  // FontSizeBase taban (olceksiz) boyut, FontScaleDpi ekran olcegi;
  // GetFontSize() == FontSizeBase * FontScaleMain * FontScaleDpi.
  ImGuiStyle &st = ImGui::GetStyle();
  st.FontSizeBase = font_px_; // 0 = yuklu yazi tipinin kendi boyutu
  st.FontScaleDpi = s;
}

void EditorUi::set_pointer_scale(float s) { pointer_scale_ = s > 0.0f ? s : 1.0f; }

// Girdi -> ImGui olay kuyrugu. Kenar tespiti burada; ImGui'nin kendi durumu
// SADECE olaylarla ilerler, her kare tam durum GONDERILMEZ.
void EditorUi::push_input(const platform::InputState *in) {
  ImGuiIO &io = ImGui::GetIO();
  if (!in) return;
  io.AddMousePosEvent((float)(in->mouse_x * pointer_scale_), (float)(in->mouse_y * pointer_scale_));
  for (int b = 0; b < 3; b++)
    if (in->mouse_down[b] != prev_mouse_[b]) { io.AddMouseButtonEvent(b, in->mouse_down[b]); prev_mouse_[b] = in->mouse_down[b]; }
  const double ds = in->scroll_y - prev_scroll_;
  if (ds != 0) { io.AddMouseWheelEvent(0.0f, (float)ds); prev_scroll_ = in->scroll_y; }
  for (int k = 0; k < 512; k++)
    if (in->key_down[k] != prev_keys_[k]) {
      prev_keys_[k] = in->key_down[k];
      const ImGuiKey ik = map_key(k);
      if (ik != ImGuiKey_None) io.AddKeyEvent(ik, in->key_down[k]);
    }
  // Degistiriciler SOL/SAG'IN BIRLESIMIDIR — tek tusun kenarindan degil.
  // Eskiden her tus kendi kenarinda ImGuiMod_* gonderiyordu: Sol Ctrl BASILIYKEN
  // Sag Ctrl'a basip birakmak "Ctrl kalkti" olayi uretiyor ve o andan sonra
  // Ctrl+S / Ctrl+Z / Ctrl+A calismiyordu (Sol Ctrl hala basili olmasina ragmen),
  // ta ki Sol Ctrl birakilip yeniden basilana kadar. AddKeyEvent ayni degeri
  // ikinci kez kuyruga KOYMAZ, bu yuzden her kare kosulsuz gondermek bedavadir.
  io.AddKeyEvent(ImGuiMod_Ctrl, in->key_down[GLFW_KEY_LEFT_CONTROL] || in->key_down[GLFW_KEY_RIGHT_CONTROL]);
  io.AddKeyEvent(ImGuiMod_Shift, in->key_down[GLFW_KEY_LEFT_SHIFT] || in->key_down[GLFW_KEY_RIGHT_SHIFT]);
  io.AddKeyEvent(ImGuiMod_Alt, in->key_down[GLFW_KEY_LEFT_ALT] || in->key_down[GLFW_KEY_RIGHT_ALT]);
  io.AddKeyEvent(ImGuiMod_Super, in->key_down[GLFW_KEY_LEFT_SUPER] || in->key_down[GLFW_KEY_RIGHT_SUPER]);
  for (uint32_t i = 0; i < in->char_count; i++) io.AddInputCharacter(in->chars[i]);
}

void EditorUi::begin_frame(const platform::InputState *in, float width, float height, float dt) {
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(width > 1 ? width : 1, height > 1 ? height : 1);
  io.DeltaTime = dt > 0 ? dt : 1.0f / 60.0f;
  push_input(in);
  ImGui_ImplVulkan_NewFrame();
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();
}

void EditorUi::end_frame() {
  ImGui::Render();
  ImDrawData *dd = ImGui::GetDrawData();
  stats_ = EditorUiStats{};
  if (dd) { stats_.vertices = (uint32_t)dd->TotalVtxCount; stats_.indices = (uint32_t)dd->TotalIdxCount; stats_.draw_lists = (uint32_t)dd->CmdLists.Size; }
}

void EditorUi::record(VkCommandBuffer cb) {
  ImDrawData *dd = ImGui::GetDrawData();
  if (dd) ImGui_ImplVulkan_RenderDrawData(dd, cb);
}

bool EditorUi::wants_mouse() const { return ok_ && ImGui::GetIO().WantCaptureMouse; }
bool EditorUi::wants_keyboard() const { return ok_ && ImGui::GetIO().WantCaptureKeyboard; }
bool EditorUi::wants_text_input() const { return ok_ && ImGui::GetIO().WantTextInput; }


// ===========================================================================
// Editor mantigi (ImGui'siz): coklu secim, islem gruplari, kaynak tarayici,
// tel gizmolari. Panel kodu (editor_app.cpp) yalniz bunlari cagirir; kapilar
// (tests/test_editor.cpp) ayni fonksiyonlari olcer.
// ===========================================================================

bool Selection::contains(int32_t i) const {
  for (uint32_t k = 0; k < count; k++)
    if (items[k] == i) return true;
  return false;
}
void Selection::set_single(int32_t i) {
  count = 0;
  if (i >= 0) { items[0] = i; count = 1; }
}
void Selection::erase(int32_t i) {
  for (uint32_t k = 0; k < count; k++)
    if (items[k] == i) {
      for (uint32_t j = k; j + 1 < count; j++) items[j] = items[j + 1];
      count--;
      return;
    }
}
bool Selection::toggle(int32_t i) {
  if (i < 0) return false;
  if (contains(i)) { erase(i); return false; }
  if (count >= kMax) return false;
  for (uint32_t k = count; k > 0; k--) items[k] = items[k - 1]; // en son tiklanan ana secili olur
  items[0] = i;
  count++;
  return true;
}
void Selection::after_remove(int32_t removed) {
  erase(removed);
  for (uint32_t k = 0; k < count; k++)
    if (items[k] > removed) items[k]--;
}
uint32_t Selection::sorted_desc(int32_t *out) const {
  for (uint32_t k = 0; k < count; k++) out[k] = items[k];
  for (uint32_t a = 1; a < count; a++) { // yerleştirmeli siralama (n <= 256, ayirma yok)
    const int32_t v = out[a];
    uint32_t b = a;
    while (b > 0 && out[b - 1] < v) { out[b] = out[b - 1]; b--; }
    out[b] = v;
  }
  return count;
}

void OpGroups::push(uint32_t n) {
  if (n == 0) return;
  count_ = cursor_; // yeni eylem yinele kuyrugunu siler (gunluk de siliyor)
  if (count_ >= kCap) {
    for (uint32_t i = 1; i < kCap; i++) sizes_[i - 1] = sizes_[i];
    count_ = kCap - 1;
  }
  sizes_[count_++] = n;
  cursor_ = count_;
}
void OpGroups::drop_oldest_op() {
  if (count_ > cursor_) { count_ = cursor_; return; }
  if (cursor_ == 0) return;
  if (sizes_[0] > 1) { sizes_[0]--; return; }
  for (uint32_t i = 1; i < count_; i++) sizes_[i - 1] = sizes_[i];
  count_--;
  cursor_--;
}
uint32_t OpGroups::undo_size() { return cursor_ ? sizes_[--cursor_] : 1u; }
uint32_t OpGroups::redo_size() { return cursor_ < count_ ? sizes_[cursor_++] : 1u; }

namespace {
bool ends_with_ci(const char *s, const char *suf) {
  const size_t ls = std::strlen(s), lf = std::strlen(suf);
  if (lf > ls) return false;
  for (size_t i = 0; i < lf; i++) {
    char a = s[ls - lf + i], b = suf[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}
} // namespace

uint32_t editor_scan_assets(const char *dir, const content::SceneDesc &d, AssetFile *out, uint32_t cap) {
  if (!dir || !*dir || !out || cap == 0) return 0;
  DIR *dp = ::opendir(dir);
  if (!dp) return 0;
  uint32_t n = 0;
  for (struct dirent *de = ::readdir(dp); de; de = ::readdir(dp)) {
    const char *nm = de->d_name;
    if (nm[0] == '.') continue; // gizli + . / ..
    const bool anim = ends_with_ci(nm, ".animator");
    if (!anim && !ends_with_ci(nm, ".gltf") && !ends_with_ci(nm, ".glb") && !ends_with_ci(nm, ".stl") && !ends_with_ci(nm, ".obj") && !ends_with_ci(nm, ".fbx") && !ends_with_ci(nm, ".ply") &&
        !ends_with_ci(nm, ".usda") && !ends_with_ci(nm, ".usd") && !ends_with_ci(nm, ".usdz") && !ends_with_ci(nm, ".usdc")) continue;   // M2: STL/OBJ; A3: .animator; madde 4: FBX; PLY; USD
    if (std::strlen(nm) >= content::kScenePathLen) continue;
    // Dolunca KESMEK yerine alfabetik ilk `cap` tutulur: eskiden ilk `cap` dosya readdir SIRASIYLA aliniyordu ve hangi dosyalarin
    // listelendigi dosya sistemine bagliydi (2026-11-16: btrfs'te yesil, CI ext4'te .fbx'ler girip lod_sphere disarida kaldi).
    if (n >= cap && std::strcmp(nm, out[n - 1].name) >= 0) continue;
    if (n >= cap) n--;   // en sondakini (alfabetik en buyuk) at, yenisi sirali eklenecek
    AssetFile f;
    std::snprintf(f.name, sizeof f.name, "%s", nm);
    f.kind = anim ? AssetKind::Animator : AssetKind::Model;
    for (uint32_t i = 0; i < d.asset_count && !anim; i++)
      if (!std::strcmp(d.assets[i], nm)) { f.in_scene = true; f.index = (int32_t)i; break; }
    uint32_t k = n; // ada gore sirali ekle: readdir sirasi dosya sistemine bagli
    while (k > 0 && std::strcmp(out[k - 1].name, f.name) > 0) { out[k] = out[k - 1]; k--; }
    out[k] = f;
    n++;
  }
  ::closedir(dp);
  return n;
}

ScriptScanResult editor_scan_scripts(const char *scene_dir, const char *tulpar_root,
                                     char (*out)[content::kScenePathLen], uint32_t cap,
                                     FileEntry *scratch, uint32_t scratch_cap) {
  ScriptScanResult r{};
  if (!out || cap == 0 || !scratch || scratch_cap == 0) return r;

  // Tek bir kokten toplayip `out`a ekleyen yerel yardimci. Onek bos olabilir
  // (sahne dizini) ya da "tulpar/" olabilir.
  auto topla = [&](const char *kok, const char *onek, bool &ok_out) {
    if (!kok || !*kok) return;
    const FileTreeResult t = file_list_tree(kok, ".tpr", scratch, scratch_cap);
    ok_out = t.ok;
    if (!t.ok) {
      if (r.err[0] == 0) std::snprintf(r.err, sizeof r.err, "%s", t.err);
      return;
    }
    r.truncated += t.truncated;
    r.clipped += t.depth_clipped + t.dirs_clipped;
    for (uint32_t i = 0; i < t.count; i++) {
      if (r.count >= cap) { r.truncated++; continue; }
      const int n = onek && *onek ? std::snprintf(out[r.count], content::kScenePathLen, "%s%s", onek, scratch[i].name)
                                  : std::snprintf(out[r.count], content::kScenePathLen, "%s", scratch[i].name);
      // SESSIZ KIRPMA YOK: sigmayan yol listeye girmez, sayilir. Kirpilmis bir
      // betik yolu var olmayan bir dosyayi gosterir ve bunu kimse soylemez.
      if (n < 0 || n >= (int)content::kScenePathLen) { out[r.count][0] = 0; r.truncated++; continue; }
      r.count++;
    }
  };

  topla(scene_dir, nullptr, r.scene_ok);
  // Ikinci kok BIRINCININ sonuclarini silmez: biri acilamazsa digeri yine
  // listelenir. (Ilk hali ikisini tek cagrida birlestirseydi eksik bir kok
  // butun listeyi bosaltirdi.)
  topla(tulpar_root, "tulpar/", r.tulpar_ok);
  return r;
}

void editor_script_base(const char *path, char *out, uint32_t cap) {
  if (!out || cap == 0) return;
  out[0] = 0;
  if (!path || !*path) return;
  const char *b = path;
  for (const char *p = path; *p; p++)
    if (*p == '/' || *p == '\\') b = p + 1;
  uint32_t n = 0;
  while (b[n] && b[n] != '.' && n + 1 < cap) { out[n] = b[n]; n++; }
  out[n] = 0;
}

bool editor_script_name_ok(const char *base, char *why, uint32_t why_cap) {
  auto red = [&](const char *m) { if (why && why_cap) std::snprintf(why, why_cap, "%s", m); return false; };
  if (!base || !*base) return red("dosya adi bos");
  if (base[0] >= '0' && base[0] <= '9') return red("dosya adi rakamla baslayamaz (kanca adi bir fonksiyon adi)");
  for (const char *p = base; *p; p++) {
    const unsigned char c = (unsigned char)*p;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    if (ok) continue;
    if (c > 127) return red("dosya adinda Turkce/ASCII disi harf var: kanca sembolu boyle bir adla OLCULMEDI");
    return red("dosya adinda yalniz harf, rakam ve _ olabilir ('-', bosluk olmaz)");
  }
  if (why && why_cap) why[0] = 0;
  return true;
}

bool editor_script_label(const char *abs_path, const char *scene_dir, const char *tulpar_root, char *out, uint32_t cap) {
  if (!abs_path || !out || cap == 0) return false;
  // "kok/" oneki mi? Sondaki '/' SART: "/a/tulpar2/x.tpr" "/a/tulpar" altinda DEGIL.
  auto altinda = [&](const char *kok) -> const char * {
    if (!kok || !*kok) return nullptr;
    size_t n = std::strlen(kok);
    while (n > 1 && (kok[n - 1] == '/' || kok[n - 1] == '\\')) n--;
    if (std::strncmp(abs_path, kok, n) != 0) return nullptr;
    if (abs_path[n] != '/' && abs_path[n] != '\\') return nullptr;
    return abs_path + n + 1;
  };
  int w;
  if (const char *r = altinda(scene_dir)) w = std::snprintf(out, cap, "%s", r);
  else if (const char *t = altinda(tulpar_root)) w = std::snprintf(out, cap, "tulpar/%s", t);
  else w = std::snprintf(out, cap, "%s", abs_path);
  if (w < 0 || (uint32_t)w >= cap) { out[0] = 0; return false; } // KIRPMA YOK: kirpik yol baska dosyayi gosterir
  return true;
}

uint32_t editor_script_skeleton(const char *base, const char *import_path, char *out, uint32_t cap) {
  if (!base || !out || cap == 0) return 0;
  const char *imp = import_path && *import_path ? import_path : "<oyunun import kokunden bu dosyanin yolu>";
  const int w = std::snprintf(out, cap,
    "// Davran\xC4\xB1\xC5\x9F \xE2\x80\x94 \"%s\". Bu dosya MOTOR TARAFINDAN \xC3\x87" "ALI\xC5\x9ETIRILIR.\n"
    "//\n"
    "// Edit\xC3\xB6rde bir nesneye atan\xC4\xB1nca motor, dosya ad\xC4\xB1ndan t\xC3\xBCreyen fonksiyonlar\xC4\xB1\n"
    "// ADIYLA \xC3\xA7" "a\xC4\x9F\xC4\xB1r\xC4\xB1r. D\xC3\xB6rd\xC3\xBC de iste\xC4\x9F" "e ba\xC4\x9Fl\xC4\xB1; kullanmad\xC4\xB1\xC4\x9F\xC4\xB1n\xC4\xB1 sil:\n"
    "//\n"
    "//   %s_baslat(id)                            sahne y\xC3\xBCklenince bir kez\n"
    "//   %s_guncelle(id, dt)                      her kare, fizik ad\xC4\xB1m\xC4\xB1ndan SONRA\n"
    "//   %s_carpisma(id, diger, olay, x,y,z, hiz) her \xC3\xA7" "arp\xC4\xB1\xC5\x9Fma olay\xC4\xB1\n"
    "//   %s_bitir(id)                             sahne bo\xC5\x9F" "al\xC4\xB1rken / kapan\xC4\xB1\xC5\x9Fta\n"
    "//\n"
    "// AOT SINIRI: oyun bu dosyay\xC4\xB1 import ETMEL\xC4\xB0, yoksa motor y\xC3\xBCklemede\n"
    "// \"betik kancasi YOK\" hatas\xC4\xB1 basar:\n"
    "//\n"
    "//   import \"%s\";\n"
    "\n"
    "func %s_baslat(id) {\n"
    "    logla(\"%s basladi: \" + sahne_adi(id));\n"
    "}\n"
    "\n"
    "func %s_guncelle(id, d) {\n"
    "    // her kare: sahne_x(id), sahne_hiz_ver(id, vx, vy, vz) ...\n"
    "}\n"
    "\n"
    "func %s_bitir(id) {\n"
    "}\n",
    base, base, base, base, base, imp, base, base, base, base);
  if (w < 0 || (uint32_t)w >= cap) { out[0] = 0; return 0; }
  return (uint32_t)w;
}

bool editor_script_create(const char *abs_path, const char *import_path, char *err, uint32_t err_cap) {
  auto red = [&](const char *fmt, const char *a) { if (err && err_cap) std::snprintf(err, err_cap, fmt, a); return false; };
  if (!abs_path || !*abs_path) return red("%s", "yol bos");
  if (!ends_with_ci(abs_path, ".tpr")) return red("uzanti .tpr olmali: %s", abs_path);
  char base[128], why[160];
  editor_script_base(abs_path, base, sizeof base);
  if (!editor_script_name_ok(base, why, sizeof why)) return red("%s", why);
  if (file_exists(abs_path)) return red("dosya zaten var, uzerine YAZILMADI: %s", abs_path);
  static char buf[4096]; // iskelet ~1.3 KB; kare disi, tek thread (editor UI)
  const uint32_t n = editor_script_skeleton(base, import_path, buf, sizeof buf);
  if (!n) return red("%s", "iskelet tampona sigmadi");
  FILE *f = std::fopen(abs_path, "wb");
  if (!f) return red("yazmak icin acilamadi: %s", abs_path);
  const bool ok = std::fwrite(buf, 1, n, f) == n;
  if (std::fclose(f) != 0 || !ok) return red("yazma yarida kaldi: %s", abs_path);
  if (err && err_cap) err[0] = 0;
  return true;
}

bool editor_script_resolve(const char *label, const char *scene_dir, const char *tulpar_root, char *out, uint32_t cap) {
  if (!label || !*label || !out || cap == 0) return false;
  const bool mutlak = label[0] == '/' || label[0] == '\\' ||
                      (((label[0] | 0x20) >= 'a' && (label[0] | 0x20) <= 'z') && label[1] == ':');
  int w;
  if (mutlak) w = std::snprintf(out, cap, "%s", label);
  else if (!std::strncmp(label, "tulpar/", 7) && tulpar_root && *tulpar_root) w = std::snprintf(out, cap, "%s/%s", tulpar_root, label + 7);
  else if (scene_dir && *scene_dir) w = std::snprintf(out, cap, "%s/%s", scene_dir, label);
  else w = std::snprintf(out, cap, "%s", label);
  if (w < 0 || (uint32_t)w >= cap) { out[0] = 0; return false; }
  return true;
}

bool editor_open_with_candidates(const char *path, const CodeEditorCandidate *c, uint32_t cn, char *used, uint32_t used_cap, char *err,
                                 uint32_t err_cap) {
  if (used && used_cap) used[0] = 0;
  if (err && err_cap) err[0] = 0;
  if (!path || !*path) { if (err && err_cap) std::snprintf(err, err_cap, "yol bos"); return false; }
  char denenen[512] = {0};
  for (uint32_t i = 0; i < cn; i++) {
    const CodeEditorCandidate &a = c[i];
    if (!a.prog || !*a.prog) continue;
    char tam[1024];
    // PATH'te yoksa baslatmayi denemeden gec: "code yok" bir hata degil, sirada
    // bir sonraki var. Ama hata metnine GIRER — hicbiri acilmazsa kullanici
    // neyin denendigini gormeli.
    if (!platform::process_find_in_path(a.prog, tam, sizeof tam)) {
      const size_t l = std::strlen(denenen);
      std::snprintf(denenen + l, sizeof denenen - l, "%s%s (yok)", l ? ", " : "", a.prog);
      continue;
    }
    const char *argv[4];
    int n = 0;
    argv[n++] = tam;
    if (a.pre_arg) argv[n++] = a.pre_arg;
    argv[n++] = path;
    argv[n] = nullptr;
    platform::ProcessSpec s;
    s.argv = argv;
    char e[256];
    if (platform::process_start_detached(s, e, sizeof e)) {
      if (used && used_cap) std::snprintf(used, used_cap, "%s", tam);
      return true;
    }
    const size_t l = std::strlen(denenen);
    std::snprintf(denenen + l, sizeof denenen - l, "%s%s (%s)", l ? ", " : "", a.prog, e);
  }
  if (err && err_cap)
    std::snprintf(err, err_cap, "kod editoru acilamadi: %s. TULPAR_KOD_EDITORU ile bir program verin", denenen[0] ? denenen : "aday yok");
  return false;
}

bool editor_open_in_code_editor(const char *path, char *used, uint32_t used_cap, char *err, uint32_t err_cap) {
  char ozel[512] = {0}, vsc[1024] = {0};
  const char *env = std::getenv("TULPAR_KOD_EDITORU");
  if (env && *env) std::snprintf(ozel, sizeof ozel, "%s", env);
#if defined(_WIN32)
  // VS Code'un PATH'teki `code.cmd`si CALISTIRILMIYOR: .cmd'yi CreateProcessW
  // cmd.exe ile acar ve yol cmd kurallarindan (& ^ %) gecer. Yerine .cmd'nin
  // bir ust dizinindeki Code.exe (VS Code'un kendi yerlesimi: <kok>\bin\code.cmd).
  char cmdp[1024];
  if (platform::process_find_in_path("code.cmd", cmdp, sizeof cmdp)) {
    char *sl = std::strrchr(cmdp, '\\');
    if (sl) { *sl = 0; sl = std::strrchr(cmdp, '\\'); }
    if (sl) { *sl = 0; std::snprintf(vsc, sizeof vsc, "%s\\Code.exe", cmdp); }
  }
  if (!vsc[0] || !file_exists(vsc)) {
    const char *la = std::getenv("LOCALAPPDATA");
    vsc[0] = 0;
    if (la) std::snprintf(vsc, sizeof vsc, "%s\\Programs\\Microsoft VS Code\\Code.exe", la);
    if (vsc[0] && !file_exists(vsc)) vsc[0] = 0;
  }
  const CodeEditorCandidate adaylar[] = {{ozel, nullptr}, {vsc, nullptr}, {"notepad.exe", nullptr}};
#elif defined(__APPLE__)
  (void)vsc;
  const CodeEditorCandidate adaylar[] = {{ozel, nullptr}, {"code", nullptr}, {"open", "-t"}};
#else
  (void)vsc;
  const CodeEditorCandidate adaylar[] = {{ozel, nullptr}, {"code", nullptr}, {"codium", nullptr}, {"xdg-open", nullptr}};
#endif
  return editor_open_with_candidates(path, adaylar, (uint32_t)(sizeof adaylar / sizeof adaylar[0]), used, used_cap, err, err_cap);
}

bool editor_open_in_code_editor_at(const char *path, uint32_t line, char *used, uint32_t used_cap, char *err, uint32_t err_cap) {
#if !defined(_WIN32)
  const char *env = std::getenv("TULPAR_KOD_EDITORU");
  if (line > 0 && path && *path && !(env && *env)) {
    char yer[1100];
    const int w = std::snprintf(yer, sizeof yer, "%s:%u", path, line);
    const CodeEditorCandidate satirli[] = {{"code", "-g"}, {"codium", "-g"}};
    if (w > 0 && (uint32_t)w < sizeof yer && editor_open_with_candidates(yer, satirli, 2, used, used_cap, err, err_cap)) return true;
  }
#else
  (void)line; // Windows: Code.exe yolu ayri cozuluyor (yukarida); satirsiz yol yeterli
#endif
  return editor_open_in_code_editor(path, used, used_cap, err, err_cap);
}

bool betik_hata_konumu(const char *metin, char *dosya, uint32_t dosya_cap, uint32_t *satir) {
  if (satir) *satir = 0;
  if (dosya && dosya_cap) dosya[0] = 0;
  if (!metin || !dosya || dosya_cap < 2) return false;
  for (const char *p = std::strstr(metin, "--> "); p; p = std::strstr(p + 1, "--> ")) {
    const char *b = p + 4;
    const char *e = b;
    while (*e && *e != '\n' && *e != '\r') e++;
    while (e > b && (e[-1] == ' ' || e[-1] == '\t')) e--;
    // Sondan: [":sutun"] ":satir". Iki sayisal parca varsa sondaki sutundur.
    const char *c1 = e;
    while (c1 > b && c1[-1] >= '0' && c1[-1] <= '9') c1--;
    if (c1 == e || c1 <= b || c1[-1] != ':') continue;
    const char *son = c1 - 1; // satirin ':'i (sutun yoksa)
    const char *c2 = son;
    while (c2 > b && c2[-1] >= '0' && c2[-1] <= '9') c2--;
    const char *sayi = c1;
    if (c2 != son && c2 > b && c2[-1] == ':') { sayi = c2; son = c2 - 1; }
    const uint32_t n = (uint32_t)std::strtoul(sayi, nullptr, 10);
    const size_t yl = (size_t)(son - b);
    if (n == 0 || yl == 0 || yl >= dosya_cap) continue;
    std::memcpy(dosya, b, yl);
    dosya[yl] = 0;
    if (satir) *satir = n;
    return true;
  }
  return false;
}

void editor_saat_bicimi(float saat, char *out, uint32_t cap) {
  if (!out || !cap) return;
  if (!(saat >= 0.0f)) saat = 0.0f; // NaN dahil
  int dk = (int)std::lround(saat * 60.0f);
  if (dk > 24 * 60) dk = 24 * 60;
  std::snprintf(out, cap, "%02d:%02d", dk / 60, dk % 60);
}

float editor_zemin_ustu(const content::SceneDesc &d, float x, float z, float tavan, float varsayilan) {
  float en = -3.4e38f;
  for (uint32_t i = 0; i < d.entity_count; i++) {
    const content::SceneEntity &e = d.entities[i];
    if (e.parent >= 0 || !(e.components & content::kSceneModel) || e.primitive != (int32_t)content::kPrimCube) continue;
    if (std::fabs(e.rot_deg.x) > 0.01f || std::fabs(e.rot_deg.y) > 0.01f || std::fabs(e.rot_deg.z) > 0.01f) continue;
    const float hx = 0.5f * std::fabs(e.scale.x), hy = 0.5f * std::fabs(e.scale.y), hz = 0.5f * std::fabs(e.scale.z);
    if (x < e.pos.x - hx || x > e.pos.x + hx || z < e.pos.z - hz || z > e.pos.z + hz) continue;
    const float ust = e.pos.y + hy;
    if (ust <= tavan && ust > en) en = ust;
  }
  return en > -3.0e38f ? en : varsayilan;
}

uint32_t editor_add_asset_entity(content::SceneDesc &d, content::SceneHistory &h, const char *file, Vec3 pos, int32_t *out_asset) {
  if (out_asset) *out_asset = -1;
  if (!file || !*file) return 0;
  int32_t a = -1;
  // Yeni kaynak gunluge girer (geri alinabilir); varsa islem yok.
  const uint32_t aops = h.add_asset(d, file, &a) ? 1u : 0u;
  if (a < 0) return 0; // kaynak tablosu dolu
  if (out_asset) *out_asset = a;
  char stem[content::kSceneNameLen] = {0};
  std::snprintf(stem, sizeof stem, "%s", file);
  for (char *q = stem; *q; q++)
    if (*q == '.') { *q = 0; break; }
  content::SceneEntity e{};
  // Ad: dosyanin adi ("RobotExpressive"); ayni ad varsa _2, _3 ... Eskiden her zaman "_<varlik sayisi>" ekleniyordu
  // ("RobotExpressive_10"): kullaniciya hicbir sey soylemeyen bir sayi (A8 kullanici gezintisi, 2026-11-16).
  auto ad_var = [&](const char *ad) {
    for (uint32_t i = 0; i < d.entity_count; i++) if (!std::strcmp(d.entities[i].name, ad)) return true;
    return false;
  };
  std::snprintf(e.name, sizeof e.name, "%.24s", stem);
  for (uint32_t k = 2; ad_var(e.name) && k < 1000; k++) std::snprintf(e.name, sizeof e.name, "%.24s_%u", stem, k);
  e.pos = pos;
  e.components = content::kSceneModel;
  e.asset = a;
  return h.add_entity(d, e) ? aops + 1u : aops;
}

uint32_t editor_scan_images(const char *scene_dir, char (*out)[content::kScenePathLen], uint32_t cap) {
  if (!scene_dir || !*scene_dir || !out || cap == 0) return 0;
  uint32_t n = 0;
  auto blok = [&](const char *dir, const char *onek) {
    DIR *dp = ::opendir(dir);
    if (!dp) return;
    const uint32_t bas = n;
    for (struct dirent *de = ::readdir(dp); de; de = ::readdir(dp)) {
      const char *nm = de->d_name;
      if (nm[0] == '.') continue;
      if (!ends_with_ci(nm, ".png") && !ends_with_ci(nm, ".jpg") && !ends_with_ci(nm, ".jpeg")) continue;
      char rel[content::kScenePathLen];
      if (std::snprintf(rel, sizeof rel, "%s%s", onek, nm) >= (int)sizeof rel) continue;
      // Dolunca alfabetik ilk `cap` (editor_scan_assets ile ayni kural; readdir sirasina bagli degil).
      if (n >= cap && (n == bas || std::strcmp(rel, out[n - 1]) >= 0)) continue;
      if (n >= cap) n--;
      uint32_t k = n;
      while (k > bas && std::strcmp(out[k - 1], rel) > 0) { std::memcpy(out[k], out[k - 1], sizeof out[k]); k--; }
      std::snprintf(out[k], sizeof out[k], "%s", rel);
      n++;
    }
    ::closedir(dp);
  };
  blok(scene_dir, "");
  char alt[1200];
  std::snprintf(alt, sizeof alt, "%s/dokular", scene_dir);
  blok(alt, "dokular/");
  return n;
}

uint32_t editor_set_entity_texture(content::SceneDesc &d, content::SceneHistory &h, uint32_t ent, uint32_t slot, const char *rel,
                                   bool *out_full) {
  if (out_full) *out_full = false;
  if (ent >= d.entity_count || slot >= content::kMatTexSlots) return 0;
  uint32_t ops = 0;
  int32_t idx = -1;
  if (rel && *rel) {
    if (h.add_texture(d, rel, &idx)) ops++;
    if (idx < 0) { if (out_full) *out_full = true; return 0; }
  }
  if (d.entities[ent].mat_tex[slot] == idx) return ops;
  content::SceneEntity e = d.entities[ent];
  e.mat_tex[slot] = idx;
  if (h.set_entity(d, ent, e)) ops++;
  return ops;
}

namespace {
struct PngDosya { std::FILE *f; bool ok; };
void png_dosyaya(void *ctx, void *data, int size) {
  PngDosya *w = static_cast<PngDosya *>(ctx);
  if (w->ok && std::fwrite(data, 1, (size_t)size, w->f) != (size_t)size) w->ok = false;
}
} // namespace

bool editor_write_sample_texture(const char *scene_dir, const char *rel, const uint8_t *rgba, uint32_t w, uint32_t h, char *err,
                                 uint32_t err_cap) {
  if (err && err_cap) err[0] = 0;
  if (!scene_dir || !*scene_dir || !rel || !*rel || !rgba || !w || !h) {
    if (err) std::snprintf(err, err_cap, "gecersiz arguman");
    return false;
  }
  char yol[1200];
  if (std::snprintf(yol, sizeof yol, "%s/%s", scene_dir, rel) >= (int)sizeof yol) {
    if (err) std::snprintf(err, err_cap, "yol cok uzun");
    return false;
  }
  if (platform::fs_exists(yol)) return true; // kullanicinin dosyasi: ustune yazilmaz
  char dizin[1200];
  std::snprintf(dizin, sizeof dizin, "%s", yol);
  char *son = std::strrchr(dizin, '/');
  if (son) { *son = 0; if (!platform::fs_mkdir_p(dizin)) { if (err) std::snprintf(err, err_cap, "dizin yaratilamadi: %s", dizin); return false; } }
  std::FILE *f = std::fopen(yol, "wb");
  if (!f) { if (err) std::snprintf(err, err_cap, "yazilamadi: %s", yol); return false; }
  PngDosya pw{f, true};
  const int ok = stbi_write_png_to_func(png_dosyaya, &pw, (int)w, (int)h, 4, rgba, (int)w * 4);
  const bool kapandi = std::fclose(f) == 0;
  if (!ok || !pw.ok || !kapandi) {
    platform::fs_remove_file(yol); // yarim PNG birakilmaz (sonraki secim "zaten var" sanip bozuk dosyayi baglardi)
    if (err) std::snprintf(err, err_cap, "PNG yazilamadi: %s", yol);
    return false;
  }
  return true;
}

void editor_add_asset_neden(const content::SceneDesc &d, const char *file, char *out, uint32_t cap) {
  bool var = false;
  for (uint32_t i = 0; file && i < d.asset_count; i++)
    if (!std::strcmp(d.assets[i], file)) { var = true; break; }
  if (!var && d.asset_count >= content::kSceneMaxAssets)
    std::snprintf(out, cap, "sahne en \xC3\xA7ok %u model kayna\xC4\x9F\xC4\xB1 ta\xC5\x9F\xC4\xB1r (%u dolu): kullan\xC4\xB1lmayan bir kayna\xC4\x9F\xC4\xB1 sahneden kald\xC4\xB1r ya da modelleri tek dosyada birle\xC5\x9Ftir",
                  content::kSceneMaxAssets, d.asset_count);
  else if (d.entity_count >= content::kSceneMaxEntities)
    std::snprintf(out, cap, "sahne en çok %u varlık taşır (%u dolu): kullanılmayanları sil", content::kSceneMaxEntities, d.entity_count);
  else
    std::snprintf(out, cap, "neden bilinmiyor (dosya adı geçersiz olabilir)");
}

uint32_t selection_commit(content::SceneDesc &d, content::SceneHistory &h, const int32_t *sel, uint32_t n,
                          const content::SceneEntity *before, const content::SceneEntity *after) {
  uint32_t ops = 0;
  for (uint32_t k = 0; k < n; k++) {
    const int32_t i = sel[k];
    if (i < 0 || i >= (int32_t)d.entity_count) continue;
    d.entities[i] = before[k]; // gunluk once/sonra'yi kendisi kaydeder
    if (h.set_entity(d, (uint32_t)i, after[k])) ops++;
  }
  return ops;
}

uint32_t selection_translate(content::SceneDesc &d, content::SceneHistory &h, const int32_t *sel, uint32_t n, Vec3 delta) {
  uint32_t ops = 0;
  for (uint32_t k = 0; k < n; k++) {
    const int32_t i = sel[k];
    if (i < 0 || i >= (int32_t)d.entity_count) continue;
    content::SceneEntity after = d.entities[i];
    after.pos += delta;
    if (h.set_entity(d, (uint32_t)i, after)) ops++;
  }
  return ops;
}

uint32_t selection_remove(content::SceneDesc &d, content::SceneHistory &h, const int32_t *sel, uint32_t n) {
  int32_t idx[Selection::kMax];
  const uint32_t m = n < Selection::kMax ? n : Selection::kMax;
  for (uint32_t k = 0; k < m; k++) idx[k] = sel[k];
  for (uint32_t a = 1; a < m; a++) { // buyukten kucuge: silinen indeks sonrakileri kaydirir
    const int32_t v = idx[a];
    uint32_t b = a;
    while (b > 0 && idx[b - 1] < v) { idx[b] = idx[b - 1]; b--; }
    idx[b] = v;
  }
  uint32_t ops = 0;
  int32_t prev = -1;
  for (uint32_t k = 0; k < m; k++) {
    if (idx[k] < 0 || idx[k] == prev || idx[k] >= (int32_t)d.entity_count) continue;
    prev = idx[k];
    if (h.remove_entity(d, (uint32_t)idx[k])) ops++;
  }
  return ops;
}

namespace {
// Tel kutu: 12 kenar, her biri ince eksen hizali kutu (birim kup +-0.5).
void wire_box(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 c, Vec3 half, Vec3 color, float th, uint32_t *n) {
  const Vec3 s = half * 2.0f + Vec3{th, th, th};
  for (int a = 0; a < 4; a++) {
    const float y = (a & 1) ? half.y : -half.y, z = (a & 2) ? half.z : -half.z;
    ren.draw(cube, Mat4::translate({c.x, c.y + y, c.z + z}) * Mat4::scale({s.x, th, th}), color);
    (*n)++;
  }
  for (int a = 0; a < 4; a++) {
    const float x = (a & 1) ? half.x : -half.x, z = (a & 2) ? half.z : -half.z;
    ren.draw(cube, Mat4::translate({c.x + x, c.y, c.z + z}) * Mat4::scale({th, s.y, th}), color);
    (*n)++;
  }
  for (int a = 0; a < 4; a++) {
    const float x = (a & 1) ? half.x : -half.x, y = (a & 2) ? half.y : -half.y;
    ren.draw(cube, Mat4::translate({c.x + x, c.y + y, c.z}) * Mat4::scale({th, th, s.z}), color);
    (*n)++;
  }
}
// a -> b arasi ince kutu: sutunlar (sag, yukari, yon) * kalinlik/uzunluk.
Mat4 segment_matrix(Vec3 a, Vec3 b, float th) {
  Vec3 dv = b - a;
  float len = length(dv);
  if (len < 1e-6f) { dv = {0, 0, 1e-6f}; len = 1e-6f; }
  const Vec3 f = dv * (1.0f / len);
  const Vec3 up = std::fabs(f.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
  const Vec3 r = normalize(cross(up, f));
  const Vec3 u = cross(f, r);
  Mat4 m;
  m.m[0][0] = r.x * th; m.m[0][1] = r.y * th; m.m[0][2] = r.z * th; m.m[0][3] = 0;
  m.m[1][0] = u.x * th; m.m[1][1] = u.y * th; m.m[1][2] = u.z * th; m.m[1][3] = 0;
  m.m[2][0] = f.x * len; m.m[2][1] = f.y * len; m.m[2][2] = f.z * len; m.m[2][3] = 0;
  m.m[3][0] = (a.x + b.x) * 0.5f; m.m[3][1] = (a.y + b.y) * 0.5f; m.m[3][2] = (a.z + b.z) * 0.5f; m.m[3][3] = 1;
  return m;
}
// Ok: govde + uc (kalin kisa kutu). Donus: cizim sayisi.
uint32_t arrow(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 a, Vec3 b, Vec3 color, float th) {
  const Vec3 dv = b - a;
  const float len = length(dv);
  if (len < 1e-4f) return 0;
  const Vec3 f = dv * (1.0f / len);
  const Vec3 neck = a + f * (len * 0.82f);
  ren.draw(cube, segment_matrix(a, neck, th), color);
  ren.draw(cube, segment_matrix(neck, b, th * 3.0f), color);
  return 2;
}
// Isik varligini isaretleyen isaret: merkezden gecen 3 eksenli cubuk (yildiz,
// 3 cizim -- her eksen TEK kutu, -len..+len).
// Yaricap tel-kutusundan (wire_box) AYRI amac: o hacmi gosterir, bu "burada bir
// isik var" der -- ikisi ayni sekilde cizilince kullanicinin gordugu "duz kup"
// sorunuydu. Kup mesh KULLANMAZ demiyoruz (motor cizgiyi de kup'tan orer,
// editor_ui.hpp'nin "ayri boru hatti yok" kurali), yalniz kup TEK BASINA
// (dolgun, buyuk) yerine ince cubuklardan yildiz cizilir.
uint32_t light_glyph(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 c, Vec3 color, float th, float k = 1.0f) {
  static const Vec3 kAxes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  const float len = 0.35f * k;
  uint32_t n = 0;
  for (int a = 0; a < 3; a++) {
    ren.draw(cube, segment_matrix(c - kAxes[a] * len, c + kAxes[a] * len, th), color);
    n++;
  }
  return n;
}
// Kamera gizmosu: govde (kucuk tel kutu, "bu bos kutu degil kamera" isareti)
// + FOV/near/far'dan hesaplanan tel kafes gorus alani (yakin+uzak dortgen ve
// baglayan 4 kenar). Uzak duzlem GORSEL olarak kirpilir (golge hacmindeki
// "kilavuz, alarm degil" ilkesiyle ayni: cam_far varsayilani 200 birim,
// kirpilmezse frustum sahneye hakim olur ve hata gibi okunur).
uint32_t camera_frustum(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 eye, Vec3 fwd, Vec3 up, float fov_deg, float znear,
                         float zfar, Vec3 color, float th) {
  const float aspect = 16.0f / 9.0f;
  const float fov = (fov_deg > 1.0f ? fov_deg : 60.0f) * 3.14159265f / 180.0f;
  const float near_d = znear > 0.01f ? znear : 0.1f;
  float far_d = zfar > near_d ? zfar : 8.0f;
  if (far_d > 6.0f) far_d = 6.0f;
  const Vec3 f = length_sq(fwd) > 1e-8f ? normalize(fwd) : Vec3{0, 0, -1};
  const Vec3 u0 = length_sq(up) > 1e-8f ? normalize(up) : Vec3{0, 1, 0};
  const Vec3 r = normalize(cross(f, u0));
  const Vec3 u = cross(r, f);
  const float dists[2] = {near_d, far_d};
  Vec3 corners[2][4];
  for (int p = 0; p < 2; p++) {
    const float hh = std::tan(fov * 0.5f) * dists[p];
    const float hw = hh * aspect;
    const Vec3 center = eye + f * dists[p];
    corners[p][0] = center + r * hw + u * hh;
    corners[p][1] = center - r * hw + u * hh;
    corners[p][2] = center - r * hw - u * hh;
    corners[p][3] = center + r * hw - u * hh;
  }
  uint32_t n = 0;
  for (int p = 0; p < 2; p++)
    for (int k = 0; k < 4; k++) { ren.draw(cube, segment_matrix(corners[p][k], corners[p][(k + 1) & 3], th), color); n++; }
  for (int k = 0; k < 4; k++) { ren.draw(cube, segment_matrix(corners[0][k], corners[1][k], th), color); n++; }
  wire_box(ren, cube, eye, {0.12f, 0.12f, 0.12f}, color, th, &n);
  return n;
}
} // namespace

uint32_t editor_draw_gizmos(renderer::Renderer &ren, renderer::MeshHandle cube, const content::SceneDesc &d, const int32_t *sel,
                            uint32_t n, const GizmoOptions &o) {
  if (!cube.valid()) return 0;
  const float th = o.thickness > 0.005f ? o.thickness : 0.005f;
  uint32_t draws = 0;
  if (o.light_radius || o.light_glyph) {
    for (uint32_t i = 0; i < d.entity_count; i++) {
      const content::SceneEntity &e = d.entities[i];
      if (!(e.components & content::kSceneLight)) continue;
      // DUNYA matrisi: ebeveyni olan bir isik yerelde konumlanirsa yanlis
      // yerde cizilirdi (bu, kullanicinin gordugu yer degistirmeli "kare"
      // sorununun bir parcasiydi). scene_entity_matrix SADECE kok icin dogru.
      const Mat4 m = content::scene_entity_world_matrix(d, i);
      const Vec3 p{m.m[3][0], m.m[3][1], m.m[3][2]};
      bool is_sel = false;
      for (uint32_t k = 0; k < n && !is_sel; k++) is_sel = sel && sel[k] == (int32_t)i;
      const Vec3 tint = e.light_color * (is_sel ? 1.0f : 0.35f);
      float k = 1.0f; // isaret olcegi (kamera uzakligi; bkz. GizmoOptions::scale_by_camera)
      if (o.scale_by_camera) {
        const float dk = std::sqrt(length_sq(p - o.camera_eye)) / 10.0f;
        k = dk < 0.04f ? 0.04f : (dk > 2.0f ? 2.0f : dk);
      }
      const float thk = th * k;
      const bool directional = e.light_type == content::SceneLightType::Directional;
      // Yaricap tel-kutusu yalniz Nokta icin anlamli (Yonlu'de "yaricap" alani
      // panelde de gizli -- ikisi tutarli olmali).
      if (o.light_radius && !directional && (is_sel || !o.light_radius_selected_only)) {
        // editor.sahne'deki kirmizi isik 8 birim yaricapli; tam kalinlikta 16
        // birimlik kirmizi kutu sahneye hakim oluyor ve hata gibi okunuyordu
        // (kullanicinin gordugu "buyuk kalin kirmizi kutu" bu) -- secili
        // degilse yarim kalinlik.
        const float r = e.light_radius;
        wire_box(ren, cube, p, {r, r, r}, tint, is_sel ? thk : thk * 0.5f, &draws);
      }
      if (o.light_glyph) {
        if (directional) {
          // Nokta'nin yildizindan AYRI, taniniir bir "gunes oku": varligin
          // DONUSUNDEN (-Z sutunu, kamera gizmosuyla ayni sozlesme) hesaplanan
          // yon boyunca isaga dogru bir ok.
          const Vec3 fwd{-m.m[2][0], -m.m[2][1], -m.m[2][2]};
          const Vec3 dir = length_sq(fwd) > 1e-8f ? normalize(fwd) : Vec3{0, -1, 0};
          draws += arrow(ren, cube, p, p + dir * (1.2f * k), tint, is_sel ? thk * 1.5f : thk);
          if (e.light_godray && is_sel) {
            const Vec3 right{m.m[0][0], m.m[0][1], m.m[0][2]};
            const Vec3 up{m.m[1][0], m.m[1][1], m.m[1][2]};
            const float sp = 0.8f;
            draws += arrow(ren, cube, p + right * sp, p + right * sp + dir * 1.5f, tint * 0.8f, th);
            draws += arrow(ren, cube, p - right * sp, p - right * sp + dir * 1.5f, tint * 0.8f, th);
            draws += arrow(ren, cube, p + up * sp, p + up * sp + dir * 1.5f, tint * 0.8f, th);
            draws += arrow(ren, cube, p - up * sp, p - up * sp + dir * 1.5f, tint * 0.8f, th);
          }
        } else if (e.light_type == content::SceneLightType::Spot) {
          draws += light_glyph(ren, cube, p, tint, is_sel ? thk * 1.5f : thk, k);
          if (is_sel) {
            const Vec3 fwd{-m.m[2][0], -m.m[2][1], -m.m[2][2]};
            const Vec3 dir = length_sq(fwd) > 1e-8f ? normalize(fwd) : Vec3{0, -1, 0};
            const Vec3 right{m.m[0][0], m.m[0][1], m.m[0][2]};
            const Vec3 up{m.m[1][0], m.m[1][1], m.m[1][2]};
            const float r = e.light_radius > 0.5f ? (e.light_radius > 15.0f ? 15.0f : e.light_radius) : 5.0f;
            const float cone_rad = std::tan(e.light_spot_outer * (3.14159265f / 180.0f)) * r;
            const Vec3 base = p + dir * r;
            draws += arrow(ren, cube, p, base + up * cone_rad, tint * 0.7f, th * 0.6f);
            draws += arrow(ren, cube, p, base - up * cone_rad, tint * 0.7f, th * 0.6f);
            draws += arrow(ren, cube, p, base + right * cone_rad, tint * 0.7f, th * 0.6f);
            draws += arrow(ren, cube, p, base - right * cone_rad, tint * 0.7f, th * 0.6f);
          }
        } else {
          draws += light_glyph(ren, cube, p, tint, is_sel ? thk * 1.5f : thk, k);
        }
      }
    }
  }
  if (o.camera_frustum) {
    for (uint32_t i = 0; i < d.entity_count; i++) {
      const content::SceneEntity &e = d.entities[i];
      if (!(e.components & content::kSceneCamera)) continue;
      const Mat4 m = content::scene_entity_world_matrix(d, i);
      const Vec3 eye{m.m[3][0], m.m[3][1], m.m[3][2]};
      const Vec3 fwd{-m.m[2][0], -m.m[2][1], -m.m[2][2]};
      const Vec3 up{m.m[1][0], m.m[1][1], m.m[1][2]};
      bool is_sel = false;
      for (uint32_t k = 0; k < n && !is_sel; k++) is_sel = sel && sel[k] == (int32_t)i;
      const Vec3 color = is_sel ? Vec3{1.0f, 0.9f, 0.4f} : Vec3{0.55f, 0.75f, 0.95f};
      draws += camera_frustum(ren, cube, eye, fwd, up, e.cam_fov, e.cam_near, e.cam_far, color, is_sel ? th : th * 0.6f);
    }
  }
  if (o.shadow_volume) {
    // Golge hacmi bir KILAVUZ, alarm degil: sahnenin en buyuk kutusu oldugu
    // icin tam kalinlik + doygun mavi (eski) goruntuye hakim oluyor ve hata
    // gibi okunuyordu. Kalinlik 0.35x (0.06 -> ~0.02 dunya birimi), renk
    // solgun kursuni-mavi. Isik yaricapi ve gunes oku tam kalinlikta kalir
    // (onlar kucuk ve secilebilir; cizim sayisi degismez: 12 kenar).
    const float r = d.shadow_radius;
    wire_box(ren, cube, d.shadow_center, {r, r, r}, {0.30f, 0.38f, 0.50f}, th * 0.35f, &draws);
  }
  if (o.sun_dir) {
    const Vec3 dir = normalize(d.sun_dir); // isiga dogru (shader: dot(n, light_dir))
    const float len = d.shadow_radius > 1.0f ? d.shadow_radius * 0.8f : 4.0f;
    draws += arrow(ren, cube, d.shadow_center, d.shadow_center + dir * len, {1.0f, 0.85f, 0.25f}, th * 1.5f);
  }
  // Cevre hacimleri: yansima sondasi (IBL kure/kutu) ve yanki alani (Reverb kutu).
  // Secili olmayanlar soluk cizilir (yarim kalinlik); secili olanlar altin/sari.
  if (o.env_volumes) {
    for (uint32_t i = 0; i < d.entity_count; i++) {
      const content::SceneEntity &e = d.entities[i];
      if (e.flags & content::kSceneHidden) continue;
      bool is_sel = false;
      for (uint32_t k = 0; k < n && !is_sel; k++) is_sel = sel && sel[k] == (int32_t)i;
      if (e.components & content::kSceneRefProbe) {
        const Mat4 m = content::scene_entity_world_matrix(d, i);
        const Vec3 p{m.m[3][0], m.m[3][1], m.m[3][2]};
        const float r = e.ref_probe_radius;
        const Vec3 col = is_sel ? Vec3{1.0f, 0.95f, 0.4f} : Vec3{0.3f, 0.8f, 1.0f};
        wire_box(ren, cube, p, {r, r, r}, col, is_sel ? th : th * 0.5f, &draws);
      }
      if (e.components & content::kSceneReverb) {
        const Mat4 m = content::scene_entity_world_matrix(d, i);
        const Vec3 p{m.m[3][0], m.m[3][1], m.m[3][2]};
        const float rx = e.reverb_room_size * 10.0f;
        const float ry = e.reverb_room_size * 6.0f;
        const float rz = e.reverb_room_size * 10.0f;
        const Vec3 col = is_sel ? Vec3{1.0f, 0.95f, 0.4f} : Vec3{1.0f, 0.6f, 0.2f};
        wire_box(ren, cube, p, {rx, ry, rz}, col, is_sel ? th : th * 0.5f, &draws);
      }
    }
  }
  return draws;
}

// Donusumlu tel kutu: 12 kenar YEREL uzayda kurulur, sonra m ile dunyaya
// tasinir. wire_box eksen hizali (AABB) cizer; carpisma hacmi ise govdeyle
// birlikte DONER -- dondurulmus bir kutu govdesini AABB ile gostermek
// carpismanin gercekte nerede oldugu hakkinda yalan soylerdi.
uint32_t editor_wire_box_m(renderer::Renderer &ren, renderer::MeshHandle cube, const Mat4 &m, Vec3 half, Vec3 color,
                           float th) {
  uint32_t n = 0;
  const Vec3 h = half;
  for (int a = 0; a < 4; a++) {
    const float s0 = (a & 1) ? 1.0f : -1.0f, s1 = (a & 2) ? 1.0f : -1.0f;
    ren.draw(cube, m * Mat4::translate({0, s0 * h.y, s1 * h.z}) * Mat4::scale({h.x * 2 + th, th, th}), color); n++;
    ren.draw(cube, m * Mat4::translate({s0 * h.x, 0, s1 * h.z}) * Mat4::scale({th, h.y * 2 + th, th}), color); n++;
    ren.draw(cube, m * Mat4::translate({s0 * h.x, s1 * h.y, 0}) * Mat4::scale({th, th, h.z * 2 + th}), color); n++;
  }
  return n;
}

uint32_t editor_select_corner_segments(Vec3 lo, Vec3 hi, float oran, Vec3 *a, Vec3 *b) {
  if (oran > 0.5f) oran = 0.5f;
  if (oran < 0.0f) oran = 0.0f;
  const Vec3 d = hi - lo;
  const Vec3 l{d.x * oran, d.y * oran, d.z * oran};
  uint32_t n = 0;
  for (int k = 0; k < 8; k++) {
    const Vec3 c{(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z};
    const float sx = (k & 1) ? -1.0f : 1.0f, sy = (k & 2) ? -1.0f : 1.0f, sz = (k & 4) ? -1.0f : 1.0f; // kutunun ICINE
    a[n] = c; b[n] = Vec3{c.x + sx * l.x, c.y, c.z}; n++;
    a[n] = c; b[n] = Vec3{c.x, c.y + sy * l.y, c.z}; n++;
    a[n] = c; b[n] = Vec3{c.x, c.y, c.z + sz * l.z}; n++;
  }
  return n;
}

uint32_t editor_select_corners(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 lo, Vec3 hi, Vec3 color, float th, float oran) {
  Vec3 a[24], b[24];
  const uint32_t n = editor_select_corner_segments(lo, hi, oran, a, b);
  uint32_t c = 0;
  for (uint32_t i = 0; i < n; i++) {
    if (length_sq(b[i] - a[i]) < 1e-12f) continue; // yassi kutu (duzlem): o eksende parca yok
    ren.draw(cube, segment_matrix(a[i], b[i], th), color);
    c++;
  }
  return c;
}

uint32_t editor_wire_aabb(renderer::Renderer &ren, renderer::MeshHandle cube, Vec3 lo, Vec3 hi, Vec3 color, float th) {
  uint32_t n = 0;
  wire_box(ren, cube, (lo + hi) * 0.5f, (hi - lo) * 0.5f, color, th, &n);
  return n;
}

namespace {
bool g_gelismis = false;
} // namespace
bool editor_gelismis() { return g_gelismis; }
void editor_gelismis_ayarla(bool gelismis) { g_gelismis = gelismis; }

} // namespace tulpar::engine::app
