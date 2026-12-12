#version 450
layout(location = 0) in vec3 v_nrm;
layout(location = 1) in vec3 v_color;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec3 v_world;
layout(location = 4) in float v_viewz;
layout(set = 0, binding = 0) uniform Frame {
  mat4 viewproj;
  mat4 view;
  mat4 light_viewproj[3]; // golge kademeleri (Renderer::kMaxCascades)
  vec4 light_dir;
  vec4 ambient;
  vec4 shadow_params;  // x: 1/referans texel (dunya; 0 = olceksiz), y: sabit egilim, z: golge acik mi, w: normal kaydirma (dunya)
  vec4 cluster_params; // x: dilim olcegi, y: dilim sapmasi, z: tile genisligi px, w: tile yuksekligi px
  uvec4 cluster_grid;  // x, y, z, isik sayisi
  vec4 cascade_params; // x: kademe sayisi, y: 1/kademe, z: atlas texel x, w: atlas texel y
  vec4 fog_params; // G5 sis: x model (0 kapali, 1 dogrusal, 2 ustel, 3 ustel kare, 4 yukseklik), y yogunluk, z baslangic, w bitis
  vec4 fog_color;  // rgb DOGRUSAL sis rengi, a gunes sacilimi (Mie)
  vec4 fog_height; // x yukseklik dusus katsayisi, y taban kotu (dunya y)
} u;
layout(set = 0, binding = 1) uniform sampler2DShadow u_shadow;
layout(set = 1, binding = 0) uniform sampler2D u_albedo; // malzeme (klasik set, bindless yok)
// Malzeme PBR parametreleri (klasik set 1, bindless YOK — Dusuk sinif cihaz
// descriptorIndexing vermiyor, PLAN REV-3). Malzeme basina 64 bayt UBO
// (eskiden 32; adim boyu cihazin UBO hizasi oldugu icin GPU'da bedava —
// olculen deger Renderer::material_ubo_stride()).
layout(set = 1, binding = 1) uniform MatBlock {
  vec4 pbr;      // x metallic, y ALGISAL puruzluluk, z dielektrik yansitirlik, w model (0 Lambert, 1 PBR)
  vec4 emissive; // rgb DOGRUSAL isima, w isima gucu carpani (strength)
  vec4 tex;      // x ORM var, y normal var, z isima dokusu var, w normal olcegi
  vec4 tex2;     // x occlusion gucu (ORM.R), y/z/w bos
} u_mat;
// Doku basina degisen malzeme kanallari (glTF 2.0). Hepsi MALZEME BASINA
// TEKDUZE bir dalin ardinda: maske 0 iken bu sampler'lar HIC okunmaz, yani
// dokusuz malzeme bugunku bant genisligini ve ALU'sunu aynen odemeye devam
// eder (A/B md5 kapisi bunu olcuyor). Dal uniform tabanli oldugu icin dalga
// ici ayrisma da yok — TBDR'da eklenen tek sey GERCEKTEN kullanan malzemenin
// ornekleme maliyeti.
//
// KANAL SOZLESMESI glTF 2.0 spec'ten (cgltf saf ayristiricidir, esleme
// tasimaz): metallicRoughness dokusunda G = ROUGHNESS, B = METALLIC,
// R = occlusion (occlusionTexture cogunlukla ayni goruntu). Dokular
// CARPANLARLA CARPILIR. Kapi: content_gltf_orm_channel_mapping.
layout(set = 1, binding = 2) uniform sampler2D u_orm;      // DOGRUSAL (UNORM) yuklenir
layout(set = 1, binding = 3) uniform sampler2D u_normal;   // DOGRUSAL (UNORM) yuklenir
layout(set = 1, binding = 4) uniform sampler2D u_emissive; // sRGB yuklenir (renk)
// KONTROL kipi (UiSortMode::BlendFirst ile ayni ruh): 1 = GGX'i BILEREK yanlis
// normalize et (a^2 payi yok). Yalniz enerji kapisinin kendi duyarliligini
// olcmek icin; urun yolunda her zaman 0.
layout(constant_id = 0) const int PBR_NDF = 0;
struct PointLight { vec4 pos_radius; vec4 color_intensity; };
layout(set = 0, binding = 2) uniform Lights { PointLight l[32]; } u_lights;
layout(std430, set = 0, binding = 3) readonly buffer Clusters { uint mask[]; } u_clusters;
// Stokastik tile isiklandirma (PLAN EK A.1): kume basina ornege alinan KUYRUK
// bitleri (x) ve kuyrukta KAC isik oldugu (y). Telafi agirligi = y / bitCount(x).
// x = ornege alinan KUYRUK bitleri, y = telafi agirliginin FLOAT BIT DESENI
// (oran tahmin edicisi: kuyruk onemi / secilen onem — cluster.cpp).
layout(std430, set = 0, binding = 7) readonly buffer Stoch { uvec2 t[]; } u_stoch;
// 0 = kapali. Bu bir OZELLESTIRME sabiti: kapaliyken asagidaki kuyruk dali ve
// u_stoch okumasi boru hatti kurulumunda TAMAMEN elenir — yani kapali yol ne
// fazladan bant genisligi harcar ne de aritmetigi degisir (bit bit ayni).
layout(constant_id = 1) const int STOCHASTIC = 0;
// VSM (sanal golge haritasi, renderer/vsm_pass): 0 = kapali. Ozellestirme sabiti: kapaliyken asagidaki dal ve
// u_vsm / u_vsmt okumalari boru hatti kurulumunda elenir — CSM yolu bit bit eskisi gibi.
layout(constant_id = 2) const int VSM = 0;
// Fiziksel sayfa atlasi (karsilastirmali: 1.0 = isikli) ve sayfa tablosu. Tablo: seviye basina N x N TOROIDAL izgara,
// hucre = (paket anahtar, yuva). Anahtar burada DOGRULANIR: yerlesik olmayan ya da cakisan sayfa yanlis golge
// vermez, isikli sayilir. Baslik alanlari renderer/vsm_pass.hpp VsmTableHeader ile ayni.
layout(set = 0, binding = 8) uniform sampler2DShadow u_vsm;
layout(std430, set = 0, binding = 9) readonly buffer VsmTable {
  vec4 lu;     // xyz isik u ekseni, w: -
  vec4 lv;     // xyz isik v ekseni, w: -
  vec4 params; // x seviye 0 sayfa kenari (m), y seviye 0 uzakligi (m), z seviye sayisi, w izgara N (2^k)
  vec4 atlas;  // x karo/atlas genisligi, y karo/atlas yuksekligi, z satirdaki karo, w yarim texel (karo kesri)
  vec4 cam;    // xyz kamera, w normal kaydirma (texel)
  vec4 depth;  // x isik derinligi min, y max, z egilim (texel), w karo kenari (texel)
  uvec2 e[];
} u_vsmt;

// Kumelenmis nokta isiklar: bu pikselin kumesinin 32-bit maskesi, set bitleri
// icin Lambert + pencereli ters-kare sonum (yaricapta sifira iner).
vec3 point_lights(vec3 n) {
  if (u.cluster_grid.w == 0u) return vec3(0.0);
  uint tx = min(uint(gl_FragCoord.x / u.cluster_params.z), u.cluster_grid.x - 1u);
  uint ty = min(uint(gl_FragCoord.y / u.cluster_params.w), u.cluster_grid.y - 1u);
  float fz = floor(log(max(v_viewz, 1e-6)) * u.cluster_params.x + u.cluster_params.y);
  uint tz = uint(clamp(fz, 0.0, float(u.cluster_grid.z - 1u)));
  uint ci = (tz * u.cluster_grid.y + ty) * u.cluster_grid.x + tx;
  uint mask = u_clusters.mask[ci];
  if (STOCHASTIC == 0) {
    // KAPALI YOL — asagidaki dongu eski koddan kelimesi kelimesine ayni.
    // Bilerek kopyalandi: agirlik carpani eklenmis TEK bir dongu, 1.0 ile de
    // olsa, surucude farkli sirada katlanabilirdi; "bit bit ayni" iddiasi
    // ancak ifade ayni kalirsa savunulabilir.
    vec3 sum = vec3(0.0);
    while (mask != 0u) {
      int i = findLSB(mask);
      mask &= mask - 1u;
      PointLight L = u_lights.l[i];
      vec3 d = L.pos_radius.xyz - v_world;
      float dist2 = dot(d, d);
      float r = L.pos_radius.w;
      float x = dist2 / (r * r);
      float win = clamp(1.0 - x * x, 0.0, 1.0);
      float att = win * win / (dist2 + 1.0);
      float nl = max(dot(n, d * inversesqrt(max(dist2, 1e-8))), 0.0);
      sum += L.color_intensity.rgb * (L.color_intensity.w * att * nl);
    }
    return sum;
  }
  // STOKASTIK: kafa bitleri agirlik 1, ornege alinan kuyruk bitleri agirlik
  // (kuyruktaki toplam / ornek sayisi) — yansiz tahmin edici.
  uvec2 st = u_stoch.t[ci];
  uint tail = st.x & mask;
  float wt = uintBitsToFloat(st.y);
  vec3 sum = vec3(0.0);
  while (mask != 0u) {
    uint bit = mask & (~mask + 1u);
    int i = findLSB(mask);
    mask &= mask - 1u;
    PointLight L = u_lights.l[i];
    vec3 d = L.pos_radius.xyz - v_world;
    float dist2 = dot(d, d);
    float r = L.pos_radius.w;
    float x = dist2 / (r * r);
    float win = clamp(1.0 - x * x, 0.0, 1.0);
    float att = win * win / (dist2 + 1.0);
    float nl = max(dot(n, d * inversesqrt(max(dist2, 1e-8))), 0.0);
    float w = (tail & bit) != 0u ? wt : 1.0;
    sum += L.color_intensity.rgb * (L.color_intensity.w * att * nl * w);
  }
  return sum;
}

// --- PBR: Cook-Torrance mikroyuzey (metallic-roughness, glTF 2.0) ----------
// Mobil butce (PLAN §8/10): compute YOK, bindless YOK, LUT dokusu YOK. Butun
// terimler ALU; ortam icin analitik split-sum kullanilir (asagida gerekce).
//
// ENERJI BIRIMI — motorun mevcut sozlesmesi korunur:
//   Lambert yolu: cikti = albedo * NoL * S   (S = isik olcegi, 1/PI iceride)
// yani S = E_isik/PI. Fizikte spekuler = D*V*F*NoL*E_isik = PI*D*V*F*NoL*S.
// Bu yuzden D'nin 1/PI'si SADELESIR: asagidaki d_ggx_pi() dogrudan PI*D
// dondurur ve iki terim ayni birimde toplanir. (Ayri bir "PI" carpani yok:
// katlanmis olani tekrar carpmak enerjiyi PI^2 kaydirirdi.)
float d_ggx_pi(float NoH, float a) {
  // Filament'in yeniden duzenlemesi: (NoH*NoH - 1) float16'da hassasiyet
  // kaybediyor; (NoH*a - NoH)*NoH + 1 ayni sonucu yarim duyarlilikta korur.
  float a2 = a * a;
  float f = (NoH * a2 - NoH) * NoH + 1.0;
  if (PBR_NDF == 1) return 1.0 / (f * f); // KONTROL: a^2 normalizasyonu YOK
  return a2 / (f * f);
}
// Smith-GGX yukseklik-iliskili gorunurluk: V = G / (4 NoL NoV) — 4 NoL NoV
// boleni ICERIDE, yani spekuler = D * V * F.
float v_smith(float NoV, float NoL, float a) {
  float a2 = a * a;
  float gv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
  float gl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
  return 0.5 / max(gv + gl, 1e-5);
}
vec3 f_schlick(vec3 f0, float u) {
  float f = pow(1.0 - u, 5.0);
  return f0 + (vec3(1.0) - f0) * f; // f90 = 1
}
// Ortam spekuleri: split-sum'in DFG terimi ANALITIK (Karis'in mobil uyumu).
// NEDEN LUT DEGIL: DFG dokusu TBDR'da fazladan bir sampler + descriptor
// baglamasi + tile disi okuma demek; bu uyum LUT'tan ~%1 sapiyor ve 6 ALU
// tutuyor. NEDEN TEK TERIMLI "F0 * ortam" DEGIL: o yaklasiklamada puruzluluk
// hicbir sey yapmaz (mat metal ile ayna ayni parlar) ve grazing acida Fresnel
// yukselisi kaybolur — kapinin olctugu iki sey de olurdu.
vec2 env_dfg(float rough, float NoV) {
  const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
  const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
  vec4 r = rough * c0 + c1;
  float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
  return vec2(-1.04, 1.04) * a004 + r.zw;
}
// Kumelenmis nokta isiklar, PBR: dagilimli ve spekuler AYNI dongude toplanir
// (maske bir kez okunur, isik basina tek gecis). Sonum/pencere Lambert
// yolundakiyle AYNI formul — iki yol arasindaki fark yalniz BRDF.
void point_lights_pbr(vec3 n, vec3 vdir, float NoV, float a, vec3 f0, out vec3 dif, out vec3 spc) {
  dif = vec3(0.0);
  spc = vec3(0.0);
  if (u.cluster_grid.w == 0u) return;
  uint tx = min(uint(gl_FragCoord.x / u.cluster_params.z), u.cluster_grid.x - 1u);
  uint ty = min(uint(gl_FragCoord.y / u.cluster_params.w), u.cluster_grid.y - 1u);
  float fz = floor(log(max(v_viewz, 1e-6)) * u.cluster_params.x + u.cluster_params.y);
  uint tz = uint(clamp(fz, 0.0, float(u.cluster_grid.z - 1u)));
  uint ci = (tz * u.cluster_grid.y + ty) * u.cluster_grid.x + tx;
  uint mask = u_clusters.mask[ci];
  // Stokastik telafi PBR yolunda da gecerli (ayni maske, ayni agirlik).
  uint tail = 0u;
  float wt = 1.0;
  if (STOCHASTIC == 1) {
    uvec2 st = u_stoch.t[ci];
    tail = st.x & mask;
    wt = uintBitsToFloat(st.y);
  }
  while (mask != 0u) {
    uint bit = mask & (~mask + 1u);
    int i = findLSB(mask);
    mask &= mask - 1u;
    PointLight L = u_lights.l[i];
    vec3 d = L.pos_radius.xyz - v_world;
    float dist2 = dot(d, d);
    float r = L.pos_radius.w;
    float x = dist2 / (r * r);
    float win = clamp(1.0 - x * x, 0.0, 1.0);
    float att = win * win / (dist2 + 1.0);
    vec3 ldir = d * inversesqrt(max(dist2, 1e-8));
    float nl2 = max(dot(n, ldir), 0.0);
    if (nl2 <= 0.0) continue;
    float w = (STOCHASTIC == 1 && (tail & bit) != 0u) ? wt : 1.0;
    vec3 e = L.color_intensity.rgb * (L.color_intensity.w * att * nl2 * w);
    vec3 h = normalize(vdir + ldir);
    float NoH = clamp(dot(n, h), 0.0, 1.0);
    float VoH = clamp(dot(vdir, h), 0.0, 1.0);
    dif += e;
    spc += e * (d_ggx_pi(NoH, a) * v_smith(NoV, nl2, a)) * f_schlick(f0, VoH);
  }
}
// Kamera dunya konumu: gorunum matrisi katidir (R|t, R ortonormal), yani
// kamera = -R^T * t. Tam 4x4 tersi almaya gerek yok; tamamen uniform
// aritmetik oldugu icin surucu bunu skaler birime tasiyabilir. Ayri bir
// interpolant (v_view) eklenmedi: TBDR'da parametre tamponu bant genisligidir.
vec3 camera_world() { return -(transpose(mat3(u.view)) * u.view[3].xyz); }

// --- Teget uzayi: TUREVDEN, ek vertex verisi YOK ---------------------------
// Mikkelsen'in ortonormalize edilmemis ters teget cercevesi (Schuler'in
// "cotangent frame" turetimi). Neden vertex TANGENT'i DEGIL: paketlenmis GPU
// vertex'i bugun 20 bayt (pos float3 + oktahedral snorm16x2 normal + yarim UV)
// ve tek bir GLOBAL yerlesim — teget eklemek 4 bayt daha demek, yani normal
// haritasi KULLANMAYAN her mesh'in de vertex okumasi %20 artar. Mali'de vertex
// tamponu binning ve render gecislerinde IKI KEZ okunur, yani bedeli iki katina
// cikar. Buradaki maliyet ise yalnizca normal haritali malzemenin fragment'inda
// ~20 ALU + 4 turev. Olcum ve gerekce: renderer_normal_map_tangent_budget kapisi.
//
// Turev komutlari TEKDUZE akista olmali: dal u_mat.tex.y (UBO degeri) uzerine,
// yani cizim boyunca sabit — SPIR-V'nin "uniform control flow" sarti saglanir.
vec3 apply_normal_map(vec3 n, vec2 uv, float scale) {
  vec3 dp1 = dFdx(v_world), dp2 = dFdy(v_world);
  vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
  vec3 dp2perp = cross(dp2, n);
  vec3 dp1perp = cross(n, dp1);
  vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;
  vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;
  float inv = inversesqrt(max(dot(t, t), dot(b, b)));
  if (inv > 1e12) return n; // dejenere UV (sifir turev): geometrik normalde kal
  vec3 m = texture(u_normal, uv).xyz * 2.0 - 1.0;
  m.xy *= scale;
  return normalize(t * (inv * m.x) + b * (inv * m.y) + n * m.z);
}

vec3 shade_pbr(vec3 n_geo, vec3 albedo, float nl_geo, float vis) {
  // Doku kanallari CARPAN uzerine CARPILIR (glTF 2.0). Maske 0 iken asagidaki
  // ifadeler tam olarak eski hallerine iner: rough = clamp(u_mat.pbr.y, ...),
  // metallic = clamp(u_mat.pbr.x, ...), occ = 1.0, n = n_geo, nl = nl_geo.
  float metallic = u_mat.pbr.x;
  float rough = u_mat.pbr.y;
  float occ = 1.0;
  if (u_mat.tex.x > 0.5) {
    vec3 orm = texture(u_orm, v_uv).rgb; // R occlusion, G roughness, B metallic
    rough *= orm.g;
    metallic *= orm.b;
    occ = mix(1.0, orm.r, u_mat.tex2.x); // strength 0 = occlusion yok
  }
  vec3 n = n_geo;
  float nl = nl_geo;
  if (u_mat.tex.y > 0.5) {
    n = apply_normal_map(n_geo, v_uv, u_mat.tex.w);
    nl = max(dot(n, normalize(u.light_dir.xyz)), 0.0);
  }
  metallic = clamp(metallic, 0.0, 1.0);
  // Algisal puruzluluk (glTF) -> a = rough^2. Alt sinir: a -> 0'da D patlar
  // (tek piksellik sonsuz parlama, zamansal titreme); 0.045 Filament'in
  // onerdigi mobil tabanidir.
  rough = clamp(rough, 0.045, 1.0);
  float a = rough * rough;
  float reflectance = clamp(u_mat.pbr.z, 0.0, 1.0);
  // Metal dagilimli yansitmaz; dielektrigin F0'i renksizdir (Filament tarifi:
  // F0 = 0.16 * reflectance^2, reflectance 0.5 -> %4).
  vec3 diffuse_color = albedo * (1.0 - metallic);
  vec3 f0 = mix(vec3(0.16 * reflectance * reflectance), albedo, metallic);
  vec3 vdir = normalize(camera_world() - v_world);
  float NoV = clamp(dot(n, vdir), 1e-4, 1.0);
  // Gunes: Lambert yolundaki carpanin TA KENDISI (nl * golge * ambient.a).
  float sun = nl * vis * u.ambient.a;
  vec3 l = normalize(u.light_dir.xyz);
  vec3 h = normalize(vdir + l);
  float NoH = clamp(dot(n, h), 0.0, 1.0);
  float VoH = clamp(dot(vdir, h), 0.0, 1.0);
  vec3 spec_sun = (d_ggx_pi(NoH, a) * v_smith(NoV, nl, a)) * f_schlick(f0, VoH) * sun;
  // ORTAM: u.ambient.rgb GI sozlesmesinin ta kendisi — "albedo 1 Lambert
  // yuzeyin o yonde dondurdugu renk" = tekduze ortamin isimasi L
  // (content/gi.hpp: yuz degeri E(n)/PI). Dagilimli terim DOGRUDAN oradan
  // gelir; spekuler AYNI L'yi split-sum DFG ile agirliklandirir. Ikinci bir
  // ortam UYDURULMAZ. (Onfiltrelenmis sonda gelirse tek degisiklik: L'yi
  // yansima yonunde ornekle.)
  vec2 dfg = env_dfg(rough, NoV);
  vec3 pl_d, pl_s;
  point_lights_pbr(n, vdir, NoV, a, f0, pl_d, pl_s);
  // occlusion YALNIZ dolayli (ortam) terimi kisar — glTF spec: "indirect light".
  // Dogrudan gunes/nokta isik gomulmez. occ = 1.0 iken carpim IEEE754'te
  // birebir kimliktir, yani ORM'siz malzemenin sayisi degismez.
  vec3 amb = u.ambient.rgb * occ;
  vec3 c = diffuse_color * (amb + sun + pl_d);
  c += amb * (f0 * dfg.x + vec3(dfg.y));
  c += spec_sun + pl_s;
  return c; // isima main()'de eklenir (her iki golgeleme dali icin ORTAK)
}

// Isima (emissive) terimi. ONCEDEN yalniz shade_pbr icindeydi; Lambert
// malzemelerde isima SESSIZCE yok sayiliyordu -- glTF'ten gelen Lambert bir
// malzemeye isima rengi verilse bile ekranda hicbir sey degismiyordu.
// Artik iki dal da bunu kullanir. Isimasiz malzemede deger tam 0'dir ve
// `c + 0.0` bit-tam `c`'dir, yani eski goruntu korunur.
vec3 emissive_term() {
  vec3 emis = u_mat.emissive.rgb * u_mat.emissive.a;
  if (u_mat.tex.z > 0.5) emis *= texture(u_emissive, v_uv).rgb; // sRGB doku, ornekleme dogrusal dondurur
  return emis;
}

layout(location = 0) out vec4 o_color;

// Dogrusal aydinlatma (Filament): butun hesap dogrusal, hedef SRGB bicimliyse
// donanim kodlar; UNORM yedeginde (light_dir.w = 1) burada kodlanir.
vec3 linear_to_srgb(vec3 c) {
  c = clamp(c, 0.0, 1.0);
  return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

// Kademeli golge (CSM), ATLAS yerlesimi: kademeler tek dokuda yan yana.
// Secim KAPSAMAYA gore: en yakin (en yuksek cozunurluklu) kademeden baslanir,
// isik uzayinda [0,1] icinde kalan ILK kademe kullanilir. Kamera frustum'u
// bolunmedigi icin projeksiyon matrisinin tersi gerekmez — on-dondurmeli
// (Android) projeksiyonda da dogru calisir. 3x3 PCF, donanim karsilastirmali
// ornekleme (compareOp LESS_OR_EQUAL): texture() 1.0 = isikli.
// Kenar kacagi: tile sinirindan yarim texel iceride kalinir, komsu kademenin
// derinligi okunmaz.
float cascade_sample(int idx, vec3 wpos, float bias) {
  vec4 lp = u.light_viewproj[idx] * vec4(wpos, 1.0);
  vec3 p = lp.xyz / lp.w;
  if (p.z <= 0.0 || p.z >= 1.0) return -1.0;
  vec2 uv = p.xy * 0.5 + 0.5;
  float inset = u.cascade_params.w; // bir texel
  if (uv.x < inset || uv.x > 1.0 - inset || uv.y < inset || uv.y > 1.0 - inset) return -1.0;
  // Atlas: x'i kademe tile'ina tasi.
  float inv_n = u.cascade_params.y;
  float base_x = (float(idx) + uv.x) * inv_n;
  float tx = u.cascade_params.z; // atlas texel x
  float ty = u.cascade_params.w; // atlas texel y
  float s = 0.0;
  for (int y = -1; y <= 1; y++)
    for (int x = -1; x <= 1; x++)
      s += texture(u_shadow, vec3(base_x + float(x) * tx, uv.y + float(y) * ty, p.z - bias));
  return s / 9.0;
}
// Kademe basina egilim carpani (Tuzaklar 8cz): akne ve kacma TEXEL'in dunya
// olcusune orantilidir; sabit egilim dis kademede (kaba texel) akne, yakinda
// (ince texel) golge kacmasi verir. Kademe matrisi ortho(-r..r) * look_at oldugu
// icin satir 0'in boyu tam 1/r (donme birim) -> texel = 2r/tile = 2*(1/tile)/boy.
// Carpan = texel * (1/texel_ref); shadow_params.x = 0 ise olceksiz (1).
// CPU kopyasi: Renderer::shadow_bias_scale (kapi: renderer_shadow_bias_scales_*).
float cascade_bias_scale(int idx) {
  if (u.shadow_params.x <= 0.0) return 1.0;
  mat4 m = u.light_viewproj[idx];
  float inv_r = length(vec3(m[0][0], m[1][0], m[2][0]));
  return 2.0 * u.cascade_params.w / inv_r * u.shadow_params.x;
}
// VSM gorunurlugu: isaretleme ile AYNI seviye secimi (kameraya uzaklik) ve ayni MUTLAK sayfa anahtari.
float vsm_visibility(float nl, vec3 n) {
  vec3 lu = u_vsmt.lu.xyz;
  vec3 lv = u_vsmt.lv.xyz;
  vec3 ld = cross(lu, lv);
  float dist = length(v_world - u_vsmt.cam.xyz);
  uint levels = uint(u_vsmt.params.z);
  uint l = 0u;
  float lim = u_vsmt.params.y;
  while (dist > lim && l + 1u < levels) {
    lim = lim * 2.0;
    l = l + 1u;
  }
  float pw = u_vsmt.params.x * float(1u << l);
  float tw = pw / u_vsmt.depth.w; // bu seviyede bir texel'in dunya boyu
  vec3 wp = v_world + n * (u_vsmt.cam.w * tw);
  float pu = dot(wp, lu) / pw;
  float pv = dot(wp, lv) / pw;
  int kx = int(floor(pu));
  int ky = int(floor(pv));
  uint gn = uint(u_vsmt.params.w);
  uint idx = l * gn * gn + (uint(ky) & (gn - 1u)) * gn + (uint(kx) & (gn - 1u));
  uvec2 e = u_vsmt.e[idx];
  uint key = (l << 28) | ((uint(kx) & 16383u) << 14) | (uint(ky) & 16383u);
  if (e.x != key) return 1.0; // sayfa yerlesik degil (ilk kareler / cakisma): isikli
  uint tx = uint(u_vsmt.atlas.z);
  vec2 org = vec2(float(e.y % tx), float(e.y / tx));
  vec2 f = clamp(vec2(pu, pv) - vec2(float(kx), float(ky)), vec2(u_vsmt.atlas.w), vec2(1.0 - u_vsmt.atlas.w));
  vec2 uv = (org + f) * u_vsmt.atlas.xy;
  float range = u_vsmt.depth.y - u_vsmt.depth.x;
  float z = (dot(wp, ld) - u_vsmt.depth.x) / range;
  float bias = u_vsmt.depth.z * tw / range * clamp(1.0 - nl, 0.15, 1.0);
  return texture(u_vsm, vec3(uv, z - bias));
}
float shadow_visibility(float nl, vec3 n) {
  if (u.shadow_params.z < 0.5) return 1.0;
  if (VSM != 0) return vsm_visibility(nl, n);
  // Egik yuzeyde akne buyur: egilim normal-isik acisiyla olceklenir.
  float bias = u.shadow_params.y * clamp(1.0 - nl, 0.15, 1.0);
  // Normal boyunca DUNYA BIRIMI kaydirma (boru hattinin depthBias'i surucuye
  // bagli; Mali'de golgeyi tamamen silmisti — Tuzaklar 8q). Ikisi de kademenin
  // texel'iyle olceklenir; kaydirilmis nokta kademe secimine de girer.
  int n_casc = int(u.cascade_params.x);
  for (int i = 0; i < 3; i++) {
    if (i >= n_casc) break;
    float k = cascade_bias_scale(i);
    float v = cascade_sample(i, v_world + n * (u.shadow_params.w * k), bias * k);
    if (v >= 0.0) return v;
  }
  return 1.0; // hicbir kademe kapsamiyor: isikli (golge hacmi sahneyi kapsamali)
}
// G5: mesafe sisi (sahne "sis" satiri, SceneWorld::fog_*). Isimadan SONRA, sRGB kodlamasindan ONCE, DOGRUSAL
// renkte. Model kare basina tekduze (dalga icinde ayrisma yok). Kapaliyken (x = 0) `c` HIC degismeden doner:
// sissiz sahnenin karesi bit-tam eskisidir. Yukseklik sisi Inigo Quilez'in analitik integrali: yogunluk
// a * exp(-b * (y - taban)), kameradan parcaya isin boyunca kapali bicimde toplanir; isin yataya yakinken
// (k ~ 0) integralin limiti d'dir (0/0 bolmesi yok). Gunese bakan isinlar sicak renge kayar (Mie, ucuz yaklasim).
vec3 apply_fog(vec3 c) {
  float mode = u.fog_params.x;
  if (mode < 0.5) return c;
  vec3 cam = camera_world();
  vec3 ray = v_world - cam;
  float d = length(ray);
  vec3 rd = ray / max(d, 1e-4);
  float f = 0.0;
  if (mode < 1.5) {
    f = (d - u.fog_params.z) / max(u.fog_params.w - u.fog_params.z, 1e-4);
  } else if (mode < 2.5) {
    f = 1.0 - exp(-u.fog_params.y * d);
  } else if (mode < 3.5) {
    float k = u.fog_params.y * d;
    f = 1.0 - exp(-k * k);
  } else {
    float b = max(u.fog_height.x, 1e-4);
    float k = rd.y * d * b;
    float span = d;
    if (abs(k) > 1e-4) {
      span = (1.0 - exp(-k)) / (rd.y * b);
    }
    float base = exp(min(-(cam.y - u.fog_height.y) * b, 60.0));
    f = 1.0 - exp(-u.fog_params.y * base * span);
  }
  float sun = pow(max(dot(rd, normalize(u.light_dir.xyz)), 0.0), 8.0);
  vec3 fc = mix(u.fog_color.rgb, vec3(1.0, 0.9, 0.7), clamp(u.fog_color.a * sun, 0.0, 1.0));
  return mix(c, fc, clamp(f, 0.0, 1.0));
}
// SANAL DOKU GERI BILDIRIMI VARYANTI (mesh_vtfb, Faz 8.5 mesh.frag ailesi; 2026-11-23). mesh.frag + VT malzemesinin
// gorunur (doku, mip, sayfa) anahtarlari 1/16 piksel deseninde renderer/gpu_request tablosuna (binding 10/11). Fragment'ta
// SSBO yazdigi icin cihazda fragmentStoresAndAtomics ister; temel mesh.frag bu gereksinimi TASIMAZ. VT_FB = 0 iken
// geri bildirim kodu boru hatti kurulumunda elenir.
// Erken derinlik testi ZORUNLU: yan etkili (SSBO yazan) fragment shader'da Mali gec teste duser ve ortulen parcalari da
// calistirir — Mali-G72 1080p'de geri bildirim maliyeti +43,9 -> +16,1 ms (2026-11-23, renderer_device_cost_vt_feedback).
layout(early_fragment_tests) in;
layout(constant_id = 3) const int VT_FB = 0;
layout(constant_id = 4) const int VT_PAGE_PX = 128;
layout(constant_id = 5) const int VT_TABLE_MASK = 4095;
layout(constant_id = 6) const int VT_LIST_CAP = 1024;
layout(std430, set = 0, binding = 10) buffer VtTable {
  uint t[];
} u_vtt;
layout(std430, set = 0, binding = 11) buffer VtPages {
  uint n[];
} u_vtp;
void vt_feedback() {
  vec2 sz = u_mat.tex2.zw;
  vec2 dx = dFdx(v_uv) * sz;
  vec2 dy = dFdy(v_uv) * sz;
  if (u_mat.tex2.y < 0.5) {
    return;
  }
  uvec2 fc = uvec2(gl_FragCoord.xy);
  if (((fc.x + fc.y * 3u) & 15u) != 0u) {
    return;
  }
  float lod = max(0.5 * log2(max(dot(dx, dx), dot(dy, dy))), 0.0);
  uint pw = uint(sz.x) / uint(VT_PAGE_PX);
  uint ph = uint(sz.y) / uint(VT_PAGE_PX);
  uint mips = uint(findMSB(max(pw, ph))) + 1u;
  uint mip = min(uint(lod), mips - 1u);
  uint mw = max(pw >> mip, 1u);
  uint mh = max(ph >> mip, 1u);
  vec2 uv = clamp(v_uv, vec2(0.0), vec2(0.999999));
  uint px = min(uint(uv.x * float(mw)), mw - 1u);
  uint py = min(uint(uv.y * float(mh)), mh - 1u);
  uint tex = uint(u_mat.tex2.y) - 1u;
  if (tex >= 63u || px >= 2048u || py >= 2048u) {
    atomicAdd(u_vtp.n[3], 1u);
    return;
  }
  uint key = (tex << 26) | (mip << 22) | (px << 11) | py;
  if (VT_FB == 2) {
    return;
  }
  uint h = key * 2654435761u;
  h = (h ^ (h >> 16)) & uint(VT_TABLE_MASK);
  for (uint probe = 0u; probe < 64u; probe++) {
    uint seen = u_vtt.t[h];
    if (seen == key) {
      return;
    }
    uint prev = seen == 4294967295u ? atomicCompSwap(u_vtt.t[h], 4294967295u, key) : seen;
    if (prev == 4294967295u) {
      uint slot = atomicAdd(u_vtp.n[0], 1u);
      if (slot < uint(VT_LIST_CAP)) {
        u_vtp.n[4u + slot] = key;
      } else {
        atomicAdd(u_vtp.n[1], 1u);
      }
      return;
    }
    if (prev == key) {
      return;
    }
    h = (h + 1u) & uint(VT_TABLE_MASK);
  }
  atomicAdd(u_vtp.n[2], 1u);
}
// SANAL DOKU ORNEKLEMESI (2026-11-25): VT malzemesinin albedo'su renderer/vt_atlas dolaylilik tablosu + fiziksel
// atlastan. Mip ve sayfa geri bildirimle AYNI formul (vt_feedback); tablo hucresi (yuva, gercek mip) verir — yerlesik
// degilse daha kaba mip, hicbir zaman gecersiz degil. Sayfa ici koordinat karo ICINE kirpilir (yarim texel): dogrusal
// suzme komsu yuvaya tasmaz. Mip'ler arasi suzme yok: floor(lod) mip'inde bilinear (en fazla 2:1 kucultme).
// Doku boyu (pw/ph/mips) tablodan degil malzemeden (tex2.zw) — VtCache ile ayni formul; tablodan yalniz mip-0 hucre tabani
// ve hucre okunur. OLCUM kipleri (urun yolunda 1): 2 = tablo okunur, atlas okunmaz; 3 = atlas okunur, tablo okunmaz
// (sentetik yuva) — Mali'deki GPU bedelini ayirmak icin (renderer_device_cost_vt_feedback).
layout(constant_id = 7) const int VT_SAMPLE = 0;
layout(constant_id = 8) const int VT_SLOTS_X = 32;
layout(constant_id = 9) const int VT_MAX_TEX = 16;
layout(set = 0, binding = 12) uniform sampler2D u_vta;
layout(std430, set = 0, binding = 13) readonly buffer VtIndir {
  uint e[];
} u_vti;
vec3 vt_sample() {
  vec2 sz = u_mat.tex2.zw;
  vec2 dx = dFdx(v_uv) * sz;
  vec2 dy = dFdy(v_uv) * sz;
  float lod = max(0.5 * log2(max(dot(dx, dx), dot(dy, dy))), 0.0);
  uint tex = uint(u_mat.tex2.y) - 1u;
  if (tex >= uint(VT_MAX_TEX)) {
    return vec3(1.0, 0.0, 1.0);
  }
  uint pw = uint(sz.x) / uint(VT_PAGE_PX);
  uint ph = uint(sz.y) / uint(VT_PAGE_PX);
  uint mips = uint(findMSB(max(pw, ph))) + 1u;
  uint mip = min(uint(lod), mips - 1u);
  uint mw = max(pw >> mip, 1u);
  uint mh = max(ph >> mip, 1u);
  vec2 uv = clamp(v_uv, vec2(0.0), vec2(0.999999));
  uint px = min(uint(uv.x * float(mw)), mw - 1u);
  uint py = min(uint(uv.y * float(mh)), mh - 1u);
  uint c = 0u;
  if (VT_SAMPLE == 3) {
    c = (((px + py * mw) & 127u) << 8) | (mip << 1) | 1u;
  } else {
    uint off = u_vti.e[tex * 4u];
    for (uint m = 0u; m < 16u; m++) {
      if (m >= mip) {
        break;
      }
      off += max(pw >> m, 1u) * max(ph >> m, 1u);
    }
    c = u_vti.e[uint(VT_MAX_TEX) * 4u + off + py * mw + px];
  }
  uint slot = c >> 8;
  uint rm = (c >> 1) & 127u;
  if (VT_SAMPLE == 2) {
    return vec3(float(slot & 255u) / 255.0, float(rm) / 8.0, 0.5);
  }
  vec2 pg = uv * vec2(float(max(pw >> rm, 1u)), float(max(ph >> rm, 1u)));
  float hp = 0.5 / float(VT_PAGE_PX);
  vec2 f = clamp(pg - floor(pg), vec2(hp), vec2(1.0 - hp));
  vec2 org = vec2(float(slot % uint(VT_SLOTS_X)), float(slot / uint(VT_SLOTS_X)));
  vec2 asz = vec2(textureSize(u_vta, 0));
  return textureLod(u_vta, (org + f) * float(VT_PAGE_PX) / asz, 0.0).rgb;
}
void main() {
  if (VT_FB != 0) vt_feedback();
  vec3 n = normalize(v_nrm);
  float nl = max(dot(n, normalize(u.light_dir.xyz)), 0.0);
  float vis = shadow_visibility(nl, n);
  vec3 albedo = texture(u_albedo, v_uv).rgb * v_color;
  if (VT_SAMPLE != 0 && u_mat.tex2.y > 0.5) albedo = vt_sample() * v_color;
  // Golgeleme modeli MALZEME basina. Lambert dali eski ifadeyle ayni; ustune
  // ISIMA terimi eklenir. Isimasiz malzemede terim tam 0 oldugu ve `c + 0.0`
  // bit-tam `c` verdigi icin eski malzemeler yine bit bit eski goruntudedir.
  // Dal malzeme basina tekduze, yani dalga icinde ayrisma yok.
  vec3 c;
  if (u_mat.pbr.w < 0.5) c = albedo * (u.ambient.rgb + nl * vis * u.ambient.a + point_lights(n));
  else c = shade_pbr(n, albedo, nl, vis);
  c += emissive_term(); // ISIMA: iki dal icin de, tonemap/sRGB'den ONCE
  c = apply_fog(c);      // G5: sis, isimadan sonra (uzaktaki isiyan nesne de sislenir)
  if (u.light_dir.w > 0.5) c = linear_to_srgb(c);
  o_color = vec4(c, 1.0);
}
