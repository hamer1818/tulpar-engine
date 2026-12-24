# ===========================================================================
# Tulpar Engine — Faz 0 (L0 platform + L1 core). AYRI agac: `tulpar`
# derleyicisine ve `tulpar_runtime`a LINKLENMEZ; ileride oyun ikilisine
# linklenir. Plan: docs/engine/MIMARI.md. Katman kurali (tools/layer_check.py)
# engine_core'un on kosulu — ihlal = build hatasi.
# ===========================================================================
# Tek basina yapilandirma (Android capraz derleme: cmake -S engine -B build-android
# -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a
# -DANDROID_PLATFORM=android-26). Ust agactan add_subdirectory ile de gelir.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.14)
  project(tulpar_engine CXX C ASM)
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
  endif()
endif()
enable_language(ASM)
find_package(Threads REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

option(ENGINE_MEM_CANARY "Arena blok kanaryalari (tasma tespiti; ship'te kapat)" ON)
option(ENGINE_TRACY "Tracy profiler istemcisi (third_party/tracy, BSD-3): profiler bolgeleri + kare isaretleri Tracy'ye de basilir" OFF)
# ASan (2026-11-22): yerelde tam koşumda bir kez `malloc(): unaligned tcache chunk detected` (Tuzaklar 8er).
# Yalniz TESHIS derlemesi; ship/CI derlemesi degil. ASan yigin cercevelerini sisirir, bu yuzden asagidaki
# cerceve kapisinin tavani YALNIZ bu kipte yukseltilir — normal derlemede kapi aynen olcer.
option(ENGINE_ASAN "AddressSanitizer teshis derlemesi (yerel; cerceve tavani 4 MB)" OFF)
if(ENGINE_ASAN)
  add_compile_options(-fsanitize=address -fsanitize-recover=address -fno-omit-frame-pointer) # recover: tek kosumda HEPSI raporlanir
  add_link_options(-fsanitize=address)
endif()

# Motorda exception ve RTTI YOK (plan L1). -Werror yok: derleyici surumune
# bagli uyari CI'i kirmasin; kod uyarisiz tutulur.
set(ENGINE_CXX_OPTS -fno-exceptions -fno-rtti -funwind-tables -Wall -Wextra)

# --- Yigin cercevesi tavani: 128 KB (E3, 2026-09-25) --------------------------
# NEDEN: SceneDesc yuzlerce KB (olculdu 2026-09-25, x86_64 GCC 16.2: E3 nesne
# ozelliklerinden once 213 144 B, sonra 378 008 B). Editorun "sahne ac" lambdasi
# onu YIGINA koyuyordu (`content::SceneDesc nd;`) ve kimse bir sey demiyordu:
# Linux'un 8 MB ana yigini bunu sindiriyor, Windows'un 1 MB'lik yigini ise
# boyle ikisini ust uste gorunce cokerdi -- ve yalniz o kullanicida. Cerceve
# boyu DERLEME aninda bilinir; o yuzden bu bir test degil, derleme hatasi.
#
# BAYRAK IKI DERLEYICIDE FARKLI YAZILIYOR (olculdu 2026-09-25, GCC 16.2.1 /
# Clang 22.1.8, 200 KB'lik cerceve):
#   GCC:   -Werror=frame-larger-than=N    -> hata. Clang bu yazimi "bilinmeyen
#          uyari secenegi" deyip YOK SAYAR: macOS ayagi hicbir sey olcmezdi.
#   Clang: -Wframe-larger-than=N -Werror=frame-larger-than -> hata. GCC ikinci
#          bayragi "boyle bir secenek yok" diye REDDEDER.
# Bu yuzden asagidaki POZITIF KONTROL yapilandirmada kosar: secilen bayraklarla
# 200 KB'lik bir cerceve DERLENMEMELI, 1 KB'lik bir cerceve DERLENMELI. Ikisinden
# biri tutmazsa yapilandirma durur -- "bayrak var sanilirken hic olcmuyordu"
# (Tuzaklar 8bd) bu kapida olamaz.
set(ENGINE_FRAME_LIMIT 131072)
if(ENGINE_ASAN)
  set(ENGINE_FRAME_LIMIT 4194304) # ASan kirmizi bolgeleri cerceveyi sisirir (yukaridaki secenek)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  set(ENGINE_FRAME_OPTS -Wframe-larger-than=${ENGINE_FRAME_LIMIT} -Werror=frame-larger-than)
else()
  set(ENGINE_FRAME_OPTS -Werror=frame-larger-than=${ENGINE_FRAME_LIMIT})
endif()
include(CheckCXXSourceCompiles)
# GCC 15+ UNION {0} (2026-11-22, Tuzaklar 8eu): GCC 15'ten beri `= {0}` otomatik omurlu bir union'in YALNIZ ilk uyesini sifirlar,
# gerisi yigindaki copte kalir (GCC 15 surum notu). mbedTLS 3.6.2'nin PSA islem yapilari (MBEDTLS_PSA_MAC_OPERATION_INIT ...) buna
# dayaniyor: HTTPS kapisinin TLS 1.3 sunucusu ssl_tls13_calc_finished_core'da psa_mac_compute = PSA_ERROR_BAD_STATE (-137) ile dustu —
# yerelde GCC 16.2.1 ile ayni derlemede bayraksiz 30/30, bayrakli 0/30; Windows UCRT64 CI'da (GCC 16.2) her kosumda. Hangi kosumun
# dusecegini yigin icerigi belirliyordu (Linux CI'nin eski GCC'si etkilenmiyor). Eski davranisi BUTUN derlemeye geri ver: ayni
# varsayima baska vendor C kodu da dayaniyor olabilir. Clang'da bayrak yok (destek denetlenir). Kapi: union_sifir_ilklendirme_tam.
include(CheckCCompilerFlag)
check_c_compiler_flag(-fzero-init-padding-bits=unions ENGINE_HAS_ZERO_INIT_UNIONS)
if(ENGINE_HAS_ZERO_INIT_UNIONS)
  add_compile_options(-fzero-init-padding-bits=unions)
endif()
string(REPLACE ";" " " _engine_frame_flags "${ENGINE_FRAME_OPTS}")
set(_engine_saved_flags "${CMAKE_REQUIRED_FLAGS}")
set(CMAKE_REQUIRED_FLAGS "${_engine_frame_flags}")
check_cxx_source_compiles("
int main(int argc, char **) { volatile char b[1024]; b[argc] = 1; return b[argc + 1]; }"
  ENGINE_FRAME_GATE_SMALL_OK)
math(EXPR _engine_frame_big "${ENGINE_FRAME_LIMIT} + 73728") # normal: 204800 (200 KB); ENGINE_ASAN: tavan + 72 KB
check_cxx_source_compiles("
int main(int argc, char **) { volatile char b[${_engine_frame_big}]; b[argc] = 1; return b[argc + 1]; }"
  ENGINE_FRAME_GATE_BIG_PASSES)
set(CMAKE_REQUIRED_FLAGS "${_engine_saved_flags}")
if(NOT ENGINE_FRAME_GATE_SMALL_OK)
  message(FATAL_ERROR "yigin cercevesi kapisi: 1 KB'lik cerceve '${_engine_frame_flags}' ile DERLENMEDI -- "
                      "bayrak bu derleyicide (${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}) baska yaziliyor")
endif()
if(ENGINE_FRAME_GATE_BIG_PASSES)
  message(FATAL_ERROR "yigin cercevesi kapisi: ${_engine_frame_big} baytlik cerceve '${_engine_frame_flags}' ile DERLENDI -- "
                      "kapi bu derleyicide (${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}) hicbir sey olcmuyor")
endif()
list(APPEND ENGINE_CXX_OPTS ${ENGINE_FRAME_OPTS})

# --- L0 ---------------------------------------------------------------------
add_library(engine_platform STATIC
    platform/fatal.cpp
    platform/paths.cpp
    platform/startup_report.cpp
    platform/time.cpp
    platform/memory.cpp
    platform/thread.cpp
    platform/crash.cpp
    platform/window.cpp
    platform/gesture.cpp
    platform/thermal.cpp
    platform/perf_hint.cpp
    platform/process.cpp
    platform/dosya_secici.cpp
    platform/fs_ops.cpp
    platform/game_channel.cpp
    platform/net.cpp
    platform/http.cpp
)
target_include_directories(engine_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw)
target_include_directories(engine_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(engine_platform PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
target_link_libraries(engine_platform PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
# mbedTLS 3.6.8 LTS (2026-11-23; 3.6.2 idi) (Apache-2.0, vendored: third_party/mbedtls, release tarball sha256
# bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b). Yalniz platform/http.cpp (HTTPS, WoE M1b)
# kullanir; masaustu + Android tek kod yolu (karar K5).
file(GLOB ENGINE_MBEDTLS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mbedtls/library/*.c)
add_library(engine_mbedtls STATIC ${ENGINE_MBEDTLS_SOURCES})
target_include_directories(engine_mbedtls PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mbedtls/include)
target_include_directories(engine_mbedtls PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mbedtls/library)
set_target_properties(engine_mbedtls PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
  target_compile_options(engine_mbedtls PRIVATE -w)
endif()
target_link_libraries(engine_platform PRIVATE engine_mbedtls)
if(WIN32)
  target_link_libraries(engine_mbedtls PUBLIC bcrypt) # mbedTLS entropi: BCryptGenRandom
endif()
# shm_open (platform/game_channel.cpp): glibc 2.34'ten once librt'de. Yeni
# glibc'de librt bos bir uyumluluk kutuphanesi; baglamak zararsiz.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(engine_platform PUBLIC rt)
endif()
# psapi: os_resident_bytes (platform/memory.cpp, GetProcessMemoryInfo). Yeni
# MinGW'de cagri kernel32'deki K32GetProcessMemoryInfo'ya da cozulur; eski
# PSAPI_VERSION=1 basliklarinda psapi.dll ister. Baglamak iki durumda da dogru.
if(WIN32)
    target_link_libraries(engine_platform PUBLIC psapi)
    # ws2_32: platform/net.cpp (Winsock UDP, teng_net_*; N2a 2026-10-23).
    target_link_libraries(engine_platform PUBLIC ws2_32)
endif()

# --- Katman denetimi --------------------------------------------------------
add_custom_target(engine_layer_check
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/layer_check.py ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "engine: katman bagimlilik denetimi (ihlal = build hatasi)"
    VERBATIM
)

# --- Ikon denetimi ----------------------------------------------------------
# Editorun kullandigi her ikon kod noktasi YUKLENEN fontlarda var mi.
# Yoksa ImGui sessizce bos kutu cizer ve arayuz hata vermeden bozulur
# (olculdu: 16 kod noktasi / 34 cagri, panel baslikleri dahil).
add_custom_target(engine_icon_check
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/icon_check.py ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "engine: editor ikon glif denetimi (eksik glif = build hatasi)"
    VERBATIM
)

# --- Oyun metni glif denetimi (Geri bildirim #20) ---------------------------
# Tulpar kaynaklarindaki her metin kod noktasi motorun HUD font atlasinda (ya da
# ASCII esleme tablosunda) mi + paketlenen DejaVuSans atlas araliklarini iceriyor
# mu. Yoksa metin HATA VERMEDEN '?' cizilir. Once kapinin kendi sinamasi.
add_custom_target(engine_glyph_check
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/glyph_check.py --oz-sinama ${CMAKE_CURRENT_SOURCE_DIR}
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/glyph_check.py ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "engine: oyun metni glif denetimi (cizilemeyen karakter = build hatasi)"
    VERBATIM
)

# --- Sahne bicim denetimi ---------------------------------------------------
# .sahne yazicisi ile ayristiricisi elle tutulan IKI ayri tablodur. Biri
# degisip oteki degismediginde derleyici susar: sahne yazilir, geri okunamaz
# ya da ALANLAR KAYAR (olculdu: arazi/su/ruzgar/voksel dortu de birer fazla
# jeton bekliyordu, pbr dali kMaxTok yuzunden hic ulasilamiyordu).
# Once kapinin KENDI sinamasi (--oz-sinama): kucuk fiksturlerde bozuk yazici/
# ayristirici ciftini YAKALIYOR, dogrusunu geciriyor mu. Kapi bir seyi
# olcemez hale gelirse (kalip kaydi, tirnakli operand gorunmez) derleme burada
# durur — "0 uyusmazlik" satiri ancak bundan sonra bir sey soyler.
add_custom_target(engine_scene_check
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/scene_check.py --oz-sinama
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/scene_check.py ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "engine: .sahne yazici/ayristirici uyum denetimi"
    VERBATIM
)

# --- Shader tazelik denetimi ------------------------------------------------
# Shader'lar GLSL yazilir, CEVRIMDISI derlenir, `rhi/shaders/*_spv.h` olarak
# DEPOYA girer (kosum aninda shader derlemesi yok). GLSL degistiginde basligi
# yeniden uretmeyi hicbir sey ZORLAMIYORDU: ne CMake, ne CI, ne bir test.
# Olculdu (EP-01): compose.frag'in FSR1/RCAS dali (kind == 3) kaynakta vardi,
# depodaki SPIR-V'de YOKTU -- UpscalerKind::FSR secen kod hata da uyari da
# almadan bilinear kosuyordu. Kapi CI'da da olcsun diye ozet katmani glslc
# GEREKTIRMEZ (baslik kaynaginin SHA-256'sini tasir); glslc varsa ustune bayt
# karsilastirmasi da kosar, yoksa bunu GORUNUR sekilde yazar.
add_custom_target(engine_shader_check
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/shader_check.py ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "engine: uretilmis SPIR-V <-> GLSL tazelik denetimi (bayat = build hatasi)"
    VERBATIM
)

# --- Tulpar baglama tazelik denetimi (K303) ----------------------------------
# tools/gen_engine_bindings.py'deki SPEC tablosu TEK kaynak; ondan uretilen
# eklenti bildirimi (tulpar/generated/tulpar-ext.json) ve ABI kilidi
# (bridge/tulpar_ext_abi.inc) depoya girer. SPEC degisip yeniden uretmeyi
# unutmak: Tulpar yeni fonksiyonu "bulunamadi" der ya da eski imzayla cagirir
# — derleme yesil kalirdi. Once kapinin KENDI sinamasi (--oz-sinama: bir
# farki yakaliyor mu), sonra asil karsilastirma.
add_custom_target(engine_bindings_check
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_engine_bindings.py --oz-sinama
    COMMAND "${Python3_EXECUTABLE}" ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_engine_bindings.py --denetle ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "engine: Tulpar eklenti bildirimi <-> SPEC tazelik denetimi (bayat = build hatasi)"
    VERBATIM
)

# --- L1 ---------------------------------------------------------------------
add_library(engine_core STATIC
    core/memory/arena.cpp
    core/memory/alloc_gate.cpp
    core/jobs/fiber.cpp
    core/jobs/job_system.cpp
    core/jobs/job_graph.cpp
    core/memory/ebr.cpp
    core/event.cpp
    core/build_info.cpp
    core/math/bvh.cpp
    core/math/spatial_hash.cpp
    core/math/nn.cpp
    core/profiler/profiler.cpp
    core/crypto/sha256.cpp
    core/jobs/fiber_switch_x86_64.S
    core/jobs/fiber_switch_aarch64.S
)
target_link_libraries(engine_core PUBLIC engine_platform)
# Ikilinin surumu (core/build_info.hpp). Bos = kaynak derlemesi; release.yml her
# isde -DTULPAR_SURUM=$SURUM verir. Kalip release.yml'deki `hazirlik` kalibinin
# AYNISI: bozuk deger yapilandirmada HATA, ikiliye sizmaz. Makro YALNIZ
# build_info.cpp'ye tanimlanir — surum degisince tek nesne dosyasi derlenir.
set(TULPAR_SURUM "" CACHE STRING "Gomulu surum etiketi (vX.Y.Z[-onek]); bos = kaynak derlemesi")
if(NOT TULPAR_SURUM STREQUAL "" AND NOT TULPAR_SURUM MATCHES "^v[0-9]+\\.[0-9]+\\.[0-9]+(-[0-9A-Za-z][0-9A-Za-z.-]*)?$")
    message(FATAL_ERROR "TULPAR_SURUM='${TULPAR_SURUM}' beklenen kaliba uymuyor: vX.Y.Z ya da vX.Y.Z-onek")
endif()
set_source_files_properties(core/build_info.cpp PROPERTIES COMPILE_DEFINITIONS "TULPAR_SURUM=\"${TULPAR_SURUM}\"")
if(ENGINE_TRACY)
    # Kapaliyken sifir maliyet (makrolar bos). Acikken: talep uzerine (sunucu
    # baglaninca kayit), ornekleme/sistem izleme/callstack kapali (mobilde izin yok),
    # yayin yok (adb forward ile 8086). Fiber destegi acik: bolgeler fiber'a baglanir.
    add_library(engine_tracy STATIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tracy/TracyClient.cpp)
    target_include_directories(engine_tracy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tracy)
    target_compile_definitions(engine_tracy PUBLIC TRACY_ENABLE TRACY_ON_DEMAND TRACY_FIBERS TRACY_NO_SAMPLING
        TRACY_NO_SYSTEM_TRACING TRACY_NO_CALLSTACK TRACY_NO_BROADCAST TRACY_NO_FRAME_IMAGE TRACY_NO_CODE_TRANSFER
        TRACY_NO_CONTEXT_SWITCH TRACY_NO_VSYNC_CAPTURE TRACY_NO_VERIFY) # NO_EXIT YOK: sunucu yoksa surec cikista sonsuza dek beklerdi (engine_tests asili kaldi, 2026-09-14)
    target_compile_options(engine_tracy PRIVATE -w)
    target_link_libraries(engine_tracy PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    target_link_libraries(engine_core PUBLIC engine_tracy)
    target_compile_definitions(engine_core PUBLIC ENGINE_TRACY=1)
endif()
target_compile_options(engine_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
if(ENGINE_MEM_CANARY)
    # PUBLIC: baslik (Arena yerlesimi) ve kutuphane ayni tanimi gormeli.
    target_compile_definitions(engine_core PUBLIC ENGINE_MEM_CANARY=1)
endif()
add_dependencies(engine_core engine_layer_check)

# --- L2 RHI (Vulkan) ---------------------------------------------------------
# Basliklar vendored, loader dlopen: link zamani Vulkan bagimliligi YOK.
add_library(engine_rhi STATIC
    rhi/vk_api.cpp
    rhi/device.cpp
    rhi/command_pools.cpp
    rhi/offscreen.cpp
    rhi/swapchain.cpp
    rhi/tile_budget.cpp
    rhi/frame_graph.cpp
    rhi/compute.cpp
)
target_include_directories(engine_rhi PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan)
target_link_libraries(engine_rhi PUBLIC engine_core ${CMAKE_DL_LIBS})
target_compile_options(engine_rhi PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
add_dependencies(engine_rhi engine_layer_check engine_shader_check)

# --- Jolt Physics (vendored, engine/third_party/jolt) ------------------------
# Plan Faz 2: "yazma, bagla". Bayraklar: platformlar arasi belirlenimlilik
# (FMA kapali), x86_64 SSE4.2 (AVX yok), ObjectStream/DebugRenderer/Profile
# kapali. Uyarilar Jolt'un kendi isi (-w).
file(GLOB_RECURSE ENGINE_JOLT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/jolt/Jolt/*.cpp)
# ObjectStream/*.cpp de derlenir: SerializableObject.cpp'deki GetRTTIOfType her
# yerden cagriliyor; serializer'in kendisi JPH_OBJECT_STREAM tanimsiz oldugu
# icin derlenmiyor (dosya ici #ifdef).
add_library(engine_jolt STATIC ${ENGINE_JOLT_SOURCES})
target_include_directories(engine_jolt PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/jolt)
target_compile_definitions(engine_jolt PUBLIC JPH_CROSS_PLATFORM_DETERMINISTIC)
# -ffp-contract=off PUBLIC: AArch64'te GCC/Clang a*b+c'yi varsayilan olarak FMA'ya
# birlestirir, x86_64'te (-mfma yok) birlestirmez -> ayni kaynak, farkli yuvarlama.
# Olculdu (CI 2026-09-14): sabit girdiyle x86_64 5dc41c2b... vs arm64 4087b9af...
# Jolt'un kendi derlemesi de bunu kapatir; define tek basina yetmiyor.
target_compile_options(engine_jolt PUBLIC -ffp-contract=off)
target_compile_options(engine_jolt PRIVATE -fno-exceptions -fno-rtti -w)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    target_compile_definitions(engine_jolt PUBLIC JPH_USE_SSE4_1 JPH_USE_SSE4_2)
    target_compile_options(engine_jolt PUBLIC -msse4.2 -mpopcnt)
endif()
target_link_libraries(engine_jolt PUBLIC Threads::Threads)

# --- meshoptimizer 1.3 (vendored, engine/third_party/meshoptimizer, MIT; v1.3 etiketi src/ degistirilmeden, 2026-11-23 — 1.2 idi) ---
# Yukleme aninda mesh optimizasyonu + LOD (Faz 6); cluster DAG'in temeli (Faz 9).
file(GLOB ENGINE_MESHOPT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/meshoptimizer/*.cpp)
add_library(engine_meshopt STATIC ${ENGINE_MESHOPT_SOURCES})
target_include_directories(engine_meshopt PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/meshoptimizer)
target_compile_options(engine_meshopt PRIVATE -fno-exceptions -fno-rtti -w)

# --- astc-encoder 5.7.1 (vendored, engine/third_party/astcenc, Apache-2.0; 5.7.1 etiketinin Source/astcenc_* dosyalari degistirilmeden, 2026-11-23 — 5.7.0 idi) ---
# Arac (engine_texpack) sikistirir; runtime yalniz ASTC LDR olmayan GPU'da (masaustu
# NVIDIA) cozer. ISA: x86_64 SSE4.1+POPCNT, AArch64 NEON, digerleri skaler.
file(GLOB ENGINE_ASTCENC_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/astcenc/astcenc_*.cpp)
add_library(engine_astcenc STATIC ${ENGINE_ASTCENC_SOURCES})
target_include_directories(engine_astcenc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/astcenc)
target_compile_options(engine_astcenc PRIVATE -fno-exceptions -fno-rtti -w)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    target_compile_definitions(engine_astcenc PRIVATE ASTCENC_SSE=41 ASTCENC_AVX=0 ASTCENC_POPCNT=1 ASTCENC_F16C=0 ASTCENC_NEON=0 ASTCENC_SVE=0)
    target_compile_options(engine_astcenc PRIVATE -msse4.1 -mpopcnt)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    target_compile_definitions(engine_astcenc PRIVATE ASTCENC_SSE=0 ASTCENC_AVX=0 ASTCENC_POPCNT=0 ASTCENC_F16C=0 ASTCENC_NEON=1 ASTCENC_SVE=0)
else()
    target_compile_definitions(engine_astcenc PRIVATE ASTCENC_SSE=0 ASTCENC_AVX=0 ASTCENC_POPCNT=0 ASTCENC_F16C=0 ASTCENC_NEON=0 ASTCENC_SVE=0)
endif()

# --- audio (L3): miniaudio (vendored, engine/third_party/miniaudio, MIT-0) ---
add_library(engine_audio STATIC audio/mixer.cpp audio/device.cpp audio/clip.cpp audio/miniaudio_impl.c) # PR #322 spatial.cpp/dsp.cpp ALINMADI: main basliklari zaten saglıyor
target_include_directories(engine_audio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio)
target_link_libraries(engine_audio PUBLIC engine_core ${CMAKE_DL_LIBS})
if(APPLE) # CoreAudio arka ucu: cerceveler (CI macOS; yerelde denenmedi)
    target_link_libraries(engine_audio PUBLIC "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox" "-framework AudioUnit")
endif()
target_compile_options(engine_audio PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> $<$<COMPILE_LANGUAGE:C>:-w>)
add_dependencies(engine_audio engine_layer_check)

# --- recastnavigation (vendored, engine/third_party/recast) ------------------
# Recast = bake (sahne derleyicisi/test), Detour = runtime sorgu.
file(GLOB ENGINE_RECAST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/recast/Recast/Source/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/recast/Detour/Source/*.cpp)
add_library(engine_recast STATIC ${ENGINE_RECAST_SOURCES})
target_include_directories(engine_recast PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/recast/Recast/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/recast/Detour/Include)
target_compile_options(engine_recast PRIVATE -fno-exceptions -fno-rtti -w -ffp-contract=off)

# --- L4 SIM (ECS, zamanlayici, sabit adim, replay, fizik, navmesh) -----------
add_library(engine_sim STATIC
    sim/ecs.cpp
    sim/ability_system.cpp
    sim/schedule.cpp
    sim/timers.cpp
    sim/physics.cpp
    sim/navmesh.cpp
    sim/animation.cpp
    sim/animator.cpp
    sim/ik.cpp
    sim/lag_compensation.cpp
    sim/camera_rig.cpp
    sim/behavior_tree.cpp
    sim/state_machine.cpp
    sim/boids.cpp
    sim/npc_motivation.cpp
    sim/neo_riemannian.cpp
    sim/chaos_physics.cpp
    sim/fluid_system.cpp
    sim/quantum_gen.cpp
    sim/ml_system.cpp
    sim/anticheat.cpp
    sim/desync.cpp
    sim/lockstep.cpp
    sim/interp.cpp
)
target_link_libraries(engine_sim PUBLIC engine_core engine_jolt engine_recast)
target_compile_options(engine_sim PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off)
# ratas (jsnell/ratas, MIT) yalniz sim/timers.cpp'nin ICINDE kullanilir --
# kendi ad alani olmadigi ve global alana `Tick`/`TimerWheel` koydugu icin
# sim/timers.hpp onu GORMEZ. Bu yuzden PUBLIC degil PRIVATE: kutuphane
# motorun geri kalanina SIZMAZ.
target_include_directories(engine_sim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
add_dependencies(engine_sim engine_layer_check)

# --- L3 RENDERER -----------------------------------------------------------------
# NOT: renderer/nextgen_render.cpp BILEREK bu listede YOK -- Intel
# MaskedOcclusionCulling'e ihtiyac duyuyor, o kutuphane bu agacin
# third_party/'sinde yok. Dosya kaynak olarak duruyor (sim/rollback.hpp ile
# ayni durum: "kod hazir, bagimlilik/kablolama bekliyor").
add_library(engine_renderer STATIC renderer/renderer.cpp renderer/cluster.cpp renderer/indirect_cull.cpp
    renderer/meshlet_pipeline.cpp renderer/lighting_pipeline.cpp renderer/debug_draw.cpp
    renderer/cluster_lod.cpp renderer/cluster_cull.cpp renderer/vsm_pages.cpp
    renderer/vsm_atlas.cpp renderer/vsm_pass.cpp renderer/gpu_request.cpp renderer/vt_cache.cpp renderer/vt_atlas.cpp)
target_include_directories(engine_renderer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/debug_draw)
target_link_libraries(engine_renderer PUBLIC engine_rhi engine_meshopt)
target_compile_options(engine_renderer PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off)
add_dependencies(engine_renderer engine_layer_check engine_shader_check)

# --- L6 CONTENT: glTF (cgltf) + goruntu (stb_image), yalniz yukleme aninda malloc ---
add_library(engine_content STATIC content/gltf.cpp content/mesh_import.cpp content/model_import.cpp content/poly.cpp content/poly_bool.cpp content/usdc.cpp content/image.cpp content/meshopt.cpp content/ktx2.cpp content/font.cpp content/scene.cpp content/scene_blob.cpp content/scene_runtime.cpp content/scene_animators.cpp content/primitives.cpp content/prefab.cpp content/vendored_impl.c content/fbx.cpp third_party/ufbx/ufbx.c content/text_shape.cpp third_party/kb/kb_text_shape_impl.c
    # --- PR #322: yeni icerik modulleri (content/pack.cpp ALINMADI: main'in
    # .tpak'i mmap'li, belirlenimli ve kapili — PR'inki daha basit bir format)
    content/voxel.cpp content/morph.cpp content/morph_pool.cpp content/retarget.cpp content/terrain.cpp content/terrain_sculpt.cpp content/lod_select.cpp content/water_wave.cpp content/wind.cpp content/occlusion.cpp content/clod_format.cpp content/device_tier.cpp content/dynamic_quality.cpp)
target_include_directories(engine_content PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ufbx
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/kb)
target_link_libraries(engine_content PUBLIC engine_renderer engine_sim engine_meshopt engine_astcenc)
target_compile_options(engine_content PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> $<$<COMPILE_LANGUAGE:C>:-w>)
add_dependencies(engine_content engine_layer_check engine_scene_check engine_glyph_check)

# --- L6 BRIDGE: Tulpar betikleri icin C ABI (teng_*), bkz. bridge/engine_api.h --------
# Masaustu: engine_bridge (+ desktop_host, GLFW dlopen). Android: tulpar_engine_android
# (asagida) ayni cekirdegi NativeActivity host + native_app_glue + Tulpar bindingleriyle
# tek arsivde toplar; `tulpar build --target=android` android/dist/<abi>/ altinda arar.
if(NOT ANDROID)
# bridge/tulpar_abi.cpp: Tulpar eklenti bildiriminin ABI kilidi (her imza
# teng_*'in gercek bildirimine atanir; kayma = derleme hatasi).
add_library(engine_bridge STATIC bridge/engine_api.cpp bridge/desktop_host.cpp app/virtual_stick.cpp bridge/tulpar_abi.cpp)
target_link_libraries(engine_bridge PUBLIC engine_content engine_renderer engine_sim engine_rhi engine_audio engine_core ${CMAKE_DL_LIBS})
target_include_directories(engine_bridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw)
target_compile_options(engine_bridge PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off)
target_compile_definitions(engine_bridge PRIVATE ENGINE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(engine_bridge engine_layer_check engine_bindings_check)

# --- engine_tulpar: TulparLang yerel eklenti yapistiricisi (K303) ------------
# Tek isi eng_init'te betik VM'ini kurmak (bridge/tulpar_kopru.cpp); geri
# kalan 207 eng_* fonksiyonunu derleyici DOGRUDAN teng_*'e indirir. Motorun
# kendi ikilileri bunu BAGLAMAZ: TulparLang runtime'inin tulpar_ext_*
# sembollerini cagirir, onlar yalniz bir Tulpar oyununun linkinde cozulur.
# alloc_gate_override.cpp BURADA (Geri bildirim #13): Tulpar oyununun kare ici
# C++ ayirmasi sayilsin. Yapistirici onun isaretine basvurur, yani arsivden
# her zaman cekilir; motorun kendi ikilileri engine_tulpar'i baglamaz.
add_library(engine_tulpar STATIC bridge/tulpar_kopru.cpp core/memory/alloc_gate_override.cpp)
target_link_libraries(engine_tulpar PUBLIC engine_bridge)
target_compile_options(engine_tulpar PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
add_dependencies(engine_tulpar engine_layer_check engine_bindings_check)

# --- ABI kilidinin POZITIF KONTROLU (yapilandirmada, bir kez) ---------------
# Kilit "tip kayarsa derlenmez" diyor; bunun gercekten oldugunu gosteren yol:
# ayni dosya kasitli bir kaymayla (TULPAR_ABI_KILIDI_BOZ) derlenmeye
# calisilir ve DUSMESI beklenir. Derlenirse kilit bir sey olcmuyor demektir.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
try_compile(_abi_kilidi_saglam ${CMAKE_BINARY_DIR}/abi_kilidi_saglam
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/bridge/tulpar_abi.cpp
    CMAKE_FLAGS "-DINCLUDE_DIRECTORIES=${CMAKE_CURRENT_SOURCE_DIR}"
    CXX_STANDARD 17)
try_compile(_abi_kilidi_bozuk ${CMAKE_BINARY_DIR}/abi_kilidi_bozuk
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/bridge/tulpar_abi.cpp
    CMAKE_FLAGS "-DINCLUDE_DIRECTORIES=${CMAKE_CURRENT_SOURCE_DIR}"
    COMPILE_DEFINITIONS -DTULPAR_ABI_KILIDI_BOZ
    CXX_STANDARD 17)
unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
if(NOT _abi_kilidi_saglam)
    message(FATAL_ERROR "engine: bridge/tulpar_abi.cpp derlenmiyor — Tulpar eklenti bildirimi (SPEC) teng_* ile uyusmuyor")
endif()
if(_abi_kilidi_bozuk)
    message(FATAL_ERROR "engine: ABI kilidi kasitli kaymayi (TULPAR_ABI_KILIDI_BOZ) YAKALAMADI — kilit bir sey olcmuyor")
endif()
message(STATUS "engine: Tulpar ABI kilidi saglam; pozitif kontrol (kasitli kayma) derlemede dustu")

# --- Tulpar EKLENTI PAKETI: yapi/tulpar-ext/ ---------------------------------
# Kurulu `tulpar` motoru bununla kullanir (derleyiciyi yeniden derlemeden):
#   tulpar --ext yapi/tulpar-ext oyun.tpr
# (ya da TULPAR_EXT_PATH, ya da tulpar/tulpar.toml [ext] paths — oradan
# `cd tulpar && tulpar examples/x.tpr` dogrudan calisir). Icerik: bildirim +
# engine.tpr (`import "engine"`) + lib/ altinda motor arsivleri. Paket
# kendi kendine yeterli; editor de bunu kullanir (<editor dizini>/tulpar-ext).
set(TULPAR_EXT_DIR ${CMAKE_BINARY_DIR}/tulpar-ext)
set(TULPAR_EXT_LIBS engine_tulpar engine_bridge engine_content engine_renderer engine_sim engine_rhi
    engine_audio engine_core engine_platform engine_mbedtls engine_jolt engine_recast engine_meshopt engine_astcenc)
# HUD fontu (+ lisansi) paketin ICINDE: kopru onu <TULPAR_EXT_PATH girdisi>/
# assets/fonts'ta da arar. Editor oyunu TULPAR_EXT_PATH ile baslattigi icin
# kurulu bir pakette (ENGINE_SOURCE_DIR yok) font buradan gelir.
set(_ext_fontlar ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/DejaVuSans.ttf ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/DejaVu-LICENSE.txt)
# Ortak oyun kutuphanesi (docs/FABRIKA.md): tulpar/kit/*.tpr -> paket kit/.
file(GLOB _ext_kit CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/kit/*.tpr)
set(_ext_kopyala)
foreach(_l ${TULPAR_EXT_LIBS})
    list(APPEND _ext_kopyala COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:${_l}> ${TULPAR_EXT_DIR}/lib/)
endforeach()
add_custom_target(engine_tulpar_ext ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${TULPAR_EXT_DIR}/lib
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/generated/tulpar-ext.json ${TULPAR_EXT_DIR}/tulpar-ext.json
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/engine.tpr ${TULPAR_EXT_DIR}/engine.tpr
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/kit ${TULPAR_EXT_DIR}/kit
    COMMAND ${CMAKE_COMMAND} -E make_directory ${TULPAR_EXT_DIR}/assets/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_ext_fontlar} ${TULPAR_EXT_DIR}/assets/fonts/
    ${_ext_kopyala}
    DEPENDS ${TULPAR_EXT_LIBS} ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/generated/tulpar-ext.json ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/engine.tpr ${_ext_fontlar} ${_ext_kit}
    COMMENT "engine: Tulpar eklenti paketi -> ${TULPAR_EXT_DIR}"
    VERBATIM
)
add_dependencies(engine_tulpar_ext engine_bindings_check)
endif()

# --- Demo uygulamasi (L5): pencere (GLFW dlopen) ya da --headless -------------
if(NOT ANDROID)
add_executable(engine_demo
    app/demo.cpp
    app/demo_app.cpp
    app/demo_scene.cpp
    app/virtual_stick.cpp
    core/memory/alloc_gate_override.cpp
)
target_link_libraries(engine_demo PRIVATE engine_content engine_renderer engine_sim engine_rhi engine_audio engine_core ${CMAKE_DL_LIBS})
target_compile_options(engine_demo PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off)
target_compile_definitions(engine_demo PRIVATE ENGINE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# --- Testler ------------------------------------------------------------------
# alloc_gate_override.cpp YURUTULEBILIRE eklenir: hangi ikilinin sayildigi
# burada gorunur (A2 kapisi).
set(ENGINE_TEST_SOURCES
    tests/test_main.cpp
    tests/test_memory.cpp
    tests/test_alloc_gate.cpp
    tests/test_fiber.cpp
    tests/test_text_shape.cpp
    tests/test_vsm.cpp
    tests/test_vt.cpp
    tests/test_jobs.cpp
    tests/test_profiler.cpp
    tests/test_geom_density.cpp
    tests/test_frame_gate.cpp
    tests/test_crash.cpp
    tests/test_process.cpp
    tests/test_dosya_secici.cpp
    tests/test_build_info.cpp
    tests/test_sha256.cpp
    tests/test_math.cpp
    tests/test_containers.cpp
    tests/test_rhi.cpp
    tests/test_vk_steady.cpp
    tests/test_audio.cpp
    tests/test_sim.cpp
    tests/test_physics.cpp
    tests/test_navmesh.cpp
    tests/test_animation.cpp
    tests/test_scene_faz2.cpp
    tests/test_renderer.cpp
    tests/test_content.cpp
    tests/test_mesh_import.cpp
    tests/test_poly.cpp
    tests/test_model_import.cpp
    tests/test_animator.cpp
    tests/test_scene_animators.cpp
    tests/test_khronos_ornekleri.cpp
    tests/test_scene.cpp
    tests/test_scene_blob.cpp
    tests/test_terrain_sculpt.cpp
    tests/test_material_textures.cpp
    tests/test_render_graph.cpp
    tests/test_temporal.cpp
    tests/test_pack.cpp
    tests/test_input.cpp
    tests/test_layout.cpp
    tests/test_reflect.cpp
    tests/test_prefab.cpp
    tests/test_graph_builder.cpp
    # --- PR #322 testleri (test_dsp/test_spatial/test_scene_format ALINMADI:
    # olctukleri surumler main'dekilerle degistirildi)
    tests/test_ik.cpp
    tests/test_lag_compensation.cpp
    tests/test_camera_rig.cpp
    tests/test_gesture.cpp
    tests/test_voxel.cpp
    tests/test_morph.cpp
    tests/test_terrain.cpp
    tests/test_lod_select.cpp
    tests/test_wind.cpp
    tests/test_particle_script.cpp
    tests/test_surface_material.cpp
    tests/test_occlusion.cpp
    tests/test_frame_pacer.cpp
    tests/test_job_graph.cpp
    tests/test_bvh.cpp
    tests/test_nn.cpp
    tests/test_replay.cpp
    tests/test_water_wave.cpp
    tests/test_random.cpp
    tests/test_noise.cpp
    tests/test_behavior_tree.cpp
    tests/test_particles.cpp
    tests/test_frame_graph.cpp
    tests/test_indirect_cull.cpp
    tests/test_chaos_physics.cpp
    tests/test_fluid_system.cpp
    tests/test_quantum_gen.cpp
    tests/test_lighting_pipeline.cpp
    tests/test_fixed.cpp
    tests/test_spatial_hash.cpp
    tests/test_debug_draw.cpp
    tests/test_timers.cpp
    tests/test_lockstep.cpp
    tests/test_net.cpp
    tests/test_http.cpp
    tests/test_state_machine.cpp
    tests/test_event_bus.cpp
    tests/test_boids.cpp
    tests/test_npc_motivation.cpp
    tests/test_neo_riemannian.cpp
    tests/test_ebr.cpp
    tests/test_cluster_lod.cpp
    tests/test_meshlet_pipeline.cpp
    tests/test_clod_format.cpp
    tests/test_cluster_cull.cpp
    tests/test_anticheat.cpp
    tests/test_desync.cpp
    tests/test_device_tier.cpp
    tests/test_dynamic_quality.cpp
    tests/test_ecs_snapshot.cpp
    tests/test_interp.cpp
    tests/test_perf_hint.cpp
    tests/test_thermal.cpp
    tests/test_rollback.cpp
)
# Fizik altin ozeti: x86_64'te hesaplanir, CI arm64 ve telefon (Kirin 970) karsilastirir.
# 0x974a766b83701597: Jolt 5.7.0, x86_64 (SSE4.2, FMA yok), 65 govde x 300 adim, baslangic donusleri SABIT bit (libm yok), 2026-11-23.
# (Jolt 5.3.0'da 0x5dc41c2bddc345cb idi, 2026-09-14: cozucu degisti, ozet de degisir — her Jolt guncellemesinde yeniden hesaplanir
# ve arm64 CI'da AYNI cikmasi beklenir.) CACHE DEGIL: CACHE iken var olan her yapi/ dizini eski degeri sakliyor, guncelleme
# yerelde "platformlar arasi FARK" diye kizariyordu (2026-11-23, Jolt 5.7 gecisinde). Disaridan ezen yok.
set(ENGINE_PHYSICS_GOLDEN_HASH "0x974a766b83701597")
# --- Dear ImGui + ImGuizmo (vendored, engine/third_party/imgui, MIT) — yalniz masaustu editor
if(NOT ANDROID)
    add_library(engine_imgui STATIC
        third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp
        third_party/imgui/imgui_widgets.cpp third_party/imgui/imgui_demo.cpp
        third_party/imgui/imgui_impl_vulkan.cpp third_party/imgui/ImGuizmo.cpp
        third_party/imgui/imnodes.cpp third_party/imgui/ImSequencer.cpp third_party/imgui/ImCurveEdit.cpp
        third_party/imgui/imgui_tulpar.cpp)
    # iconfont: yalniz #define'lerden olusan tek baslik (IconFontCppHeaders,
    # Zlib). Kod uretmez, bu yuzden ayri hedef degil -- imgui ile ayni
    # gorunurlukte olmasi yeterli (ikonlari ImGui cagrilari tuketiyor).
    target_include_directories(engine_imgui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan ${CMAKE_CURRENT_SOURCE_DIR}/third_party/iconfont)
    # Prototip yok: Vulkan fonksiyonlari bizim dlopen'li yukleyiciden (ImGui_ImplVulkan_LoadFunctions).
    target_compile_definitions(engine_imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
    target_compile_options(engine_imgui PRIVATE -fno-exceptions -fno-rtti -w)
    list(APPEND ENGINE_TEST_SOURCES tests/test_editor.cpp tests/editor_probe.cpp tests/test_editor_chrome.cpp tests/test_editor_widgets.cpp tests/test_editor_multiedit.cpp tests/test_editor_props.cpp tests/test_prefab.cpp tests/test_editor_overlay.cpp tests/test_editor_onizleme.cpp tests/test_editor_animator_grafik.cpp tests/test_editor_animator_metin.cpp tests/test_editor_camera.cpp tests/test_editor_console.cpp tests/test_editor_files.cpp tests/test_editor_textures.cpp tests/test_editor_sculpt.cpp app/editor_ui.cpp app/editor_sculpt.cpp app/editor_viewport.cpp app/editor_commands.cpp app/editor_layout.cpp app/editor_chrome.cpp app/editor_widgets.cpp app/editor_multiedit.cpp app/editor_props.cpp app/editor_overlay.cpp app/editor_onizleme.cpp app/editor_camera.cpp app/editor_console.cpp app/editor_files.cpp app/editor_game.cpp app/editor_game_view.cpp app/editor_ux.cpp app/editor_fabrika.cpp app/editor_karsilama.cpp app/editor_tur.cpp app/editor_masaustu.cpp app/editor_yardim.cpp app/editor_surucu.cpp app/editor_ajan.cpp app/editor_betik.cpp app/editor_animator_grafik.cpp app/editor_animator_metin.cpp app/editor_kod_penceresi.cpp app/editor_gecmis.cpp app/editor_tercih.cpp app/editor_ilk_adim.cpp app/editor_dil.cpp tests/test_editor_dil.cpp tests/test_editor_betik.cpp tests/test_editor_surucu.cpp tests/test_editor_ajan.cpp tests/test_editor_ux.cpp tests/test_editor_masaustu.cpp tests/test_editor_yardim.cpp tests/test_editor_fabrika.cpp tests/test_editor_game.cpp tests/test_bridge.cpp tests/test_bridge_rapor.cpp tests/test_bridge_net.cpp tests/test_bridge_para.cpp tests/test_bridge_log.cpp tests/test_game_channel.cpp)
    # Guncelleyici cekirdegi (app/updater): curl/tar alt surecleri + kurulum
    # agaci. Yalniz masaustu editorunde yasar; Android'de guncelleme magazadan.
    list(APPEND ENGINE_TEST_SOURCES tests/test_updater.cpp app/updater.cpp)
    # Guncelleme ARAYUZU (app/editor_update): Yardim menusu, rozet, pencereler,
    # ayar dosyasi, --guncelleme/--surum. Cekirdegin ustunde; ayni kosul.
    list(APPEND ENGINE_TEST_SOURCES tests/test_editor_update.cpp app/editor_update.cpp)
endif()

add_executable(engine_tests ${ENGINE_TEST_SOURCES} app/virtual_stick.cpp core/memory/alloc_gate_override.cpp)
target_link_libraries(engine_tests PRIVATE engine_content engine_renderer engine_rhi engine_sim engine_audio engine_core engine_mbedtls ${CMAKE_DL_LIBS})
if(NOT ANDROID)
    # engine_bridge: Tulpar betiklerinin gordugu C ABI (tests/test_bridge.cpp onu kosturur).
    target_link_libraries(engine_tests PRIVATE engine_imgui engine_bridge)
    target_include_directories(engine_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw)
    # --- engine_texpack: PNG -> ASTC mip zinciri -> .ktx2 (sahne derleyicisi doku dilimi)
    add_executable(engine_texpack tools/texpack.cpp)
    target_link_libraries(engine_texpack PRIVATE engine_content engine_core ${CMAKE_DL_LIBS})
    target_compile_options(engine_texpack PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
    # --- engine_sahnec: sahne derleyicisi (.sahne -> .sahneb, PLAN §6); --dump blob'u basar
    add_executable(engine_sahnec tools/sahnec.cpp)
    target_link_libraries(engine_sahnec PRIVATE engine_content engine_core ${CMAKE_DL_LIBS})
    target_compile_options(engine_sahnec PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
    # --- Ornek oyunlarin sahneleri: .sahne -> .sahneb DERLEMEDE.
    # .sahneb turetilmis ve gitignore'lu: temiz klonda yoktu, bu yuzden ornekler
    # ayni haritayi bir de KODDA kuruyordu (aksiyon: 24 satirlik yedek salon) ya da
    # "once engine_sahnec" deyip duruyordu. Blob kaynagin YANINA yazilir, cunku
    # oyunlar onu orada ariyor. engine_sahnec'e bagli: blob surumu degisince
    # (content/) ornekler kendiliginden yeniden derlenir, "eski blob" kalmaz.
    # Glob bilincli: yeni ornek sahne listeye eklenmeyi unutulamaz.
    # Oyunlar (tulpar/oyunlar/<oyun>/assets/) da ayni kuralla: oyun kendi
    # dizininden kosar ve blob'u assets/ altinda arar.
    file(GLOB ENGINE_EXAMPLE_SCENES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/examples/assets/*.sahne
                                                      ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/oyunlar/*/assets/*.sahne)
    file(GLOB ENGINE_EXAMPLE_MODELS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/examples/assets/*.gltf
                                                      ${CMAKE_CURRENT_SOURCE_DIR}/tulpar/examples/assets/*.glb)
    set(ENGINE_EXAMPLE_BLOBS)
    foreach(sahne ${ENGINE_EXAMPLE_SCENES})
        string(REGEX REPLACE "\\.sahne$" ".sahneb" blob "${sahne}")
        get_filename_component(ad "${sahne}" NAME)
        add_custom_command(OUTPUT "${blob}"
            COMMAND engine_sahnec "${sahne}" "${blob}" --onbellek "${CMAKE_CURRENT_BINARY_DIR}/.tulpar_onbellek"
            DEPENDS engine_sahnec "${sahne}" ${ENGINE_EXAMPLE_MODELS}
            COMMENT "ornek sahne: ${ad} -> .sahneb"
            VERBATIM)
        list(APPEND ENGINE_EXAMPLE_BLOBS "${blob}")
    endforeach()
    add_custom_target(engine_example_scenes ALL DEPENDS ${ENGINE_EXAMPLE_BLOBS})
    # --- engine_clodbake: glTF -> cluster LOD DAG -> .clod (sahne derleyicisinin
    # GEOMETRI dilimi). MeshDecimationTools (MIT) burada derlenir; sadelestirme
    # varlik basina BIR KEZ, cevrimdisi yapilir -- cihazda maliyeti sifirdir.
    add_executable(engine_clodbake tools/clodbake.cpp third_party/mdt/MeshDecimationTools.cpp)
    target_link_libraries(engine_clodbake PRIVATE engine_content engine_renderer engine_core ${CMAKE_DL_LIBS})
    target_include_directories(engine_clodbake PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
    # MeshDecimationTools STL/exception KULLANMIYOR, bu yuzden motorun kendi
    # derleme bayraklari burada da uygulanabilir.
    target_compile_options(engine_clodbake PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)
    # --- engine_editor: motor duzenleme kipinde (ImGui paneller + ImGuizmo), masaustu / headless
    add_executable(engine_editor app/editor.cpp app/editor_app.cpp app/editor_ui.cpp app/editor_sculpt.cpp app/editor_viewport.cpp app/editor_commands.cpp app/editor_layout.cpp app/editor_chrome.cpp app/editor_widgets.cpp app/editor_multiedit.cpp app/editor_props.cpp app/editor_overlay.cpp app/editor_onizleme.cpp app/editor_camera.cpp app/editor_console.cpp app/editor_files.cpp app/editor_game.cpp app/editor_game_view.cpp app/editor_ux.cpp app/editor_fabrika.cpp app/editor_karsilama.cpp app/editor_tur.cpp app/editor_masaustu.cpp app/editor_yardim.cpp app/editor_surucu.cpp app/editor_ajan.cpp app/editor_betik.cpp app/editor_animator_grafik.cpp app/editor_animator_metin.cpp app/editor_kod_penceresi.cpp app/editor_gecmis.cpp app/editor_tercih.cpp app/editor_ilk_adim.cpp app/editor_dil.cpp app/demo_scene.cpp app/updater.cpp)
    target_sources(engine_editor PRIVATE app/editor_update.cpp) # guncelleme arayuzu (Yardim menusu, rozet, --guncelleme)
    # Stats panelinin "Sicak Tahsis" satiri AllocGate'i okur: sayac ancak override bu ikilide
    # varsa sayar. Eskiden editorde yoktu ve satir sabit "0 Bayt" basiyordu (olculmuyordu).
    target_sources(engine_editor PRIVATE core/memory/alloc_gate_override.cpp)
    target_link_libraries(engine_editor PRIVATE engine_content engine_renderer engine_sim engine_audio engine_rhi engine_core engine_imgui ${CMAKE_DL_LIBS})
    if(WIN32)
        # psapi: durum cubugundaki RSS sayaci (GetProcessMemoryInfo). /proc yok.
        target_link_libraries(engine_editor PRIVATE psapi)
        # U7b: exe ikonu (windres) + GUI alt sistemli baslatici TulparEditor.exe. engine_editor konsol
        # uygulamasi kalir (stdout'una dayanan kapilar/testler); kurucunun kisayollari baslaticiyi
        # cagirir, o da engine_editor'u konsol penceresiz (CREATE_NO_WINDOW) acar.
        enable_language(RC)
        configure_file(${CMAKE_CURRENT_SOURCE_DIR}/tools/kurulum/editor_ikon.rc.in ${CMAKE_CURRENT_BINARY_DIR}/editor_ikon.rc @ONLY)
        target_sources(engine_editor PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/editor_ikon.rc)
        add_executable(tulpar_editor_baslatici WIN32 app/baslatici_win.cpp ${CMAKE_CURRENT_BINARY_DIR}/editor_ikon.rc)
        set_target_properties(tulpar_editor_baslatici PROPERTIES OUTPUT_NAME TulparEditor)
        target_link_options(tulpar_editor_baslatici PRIVATE -municode -static-libgcc -static-libstdc++)
        add_dependencies(engine_editor tulpar_editor_baslatici)
    endif()
    target_include_directories(engine_editor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw)
    target_compile_options(engine_editor PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off)
    target_compile_definitions(engine_editor PRIVATE ENGINE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_dependencies(engine_editor engine_icon_check)
endif()
if(WIN32)
    # UTF-8 kod sayfasi (Tuzaklar 8fn): C:\\Users\\Cagri (c-cedilla, yumusak g, noktasiz i) altinda yollar bozulmasin.
    # Paket kapisi her .exe'de arar (tools/package.sh).
    enable_language(RC)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/tools/kurulum/windows_utf8.rc.in ${CMAKE_CURRENT_BINARY_DIR}/windows_utf8.rc @ONLY)
    foreach(_e engine_tests engine_demo engine_editor engine_sahnec engine_texpack engine_clodbake)
        if(TARGET ${_e})
            target_sources(${_e} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/windows_utf8.rc)
            set_property(TARGET ${_e} APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/kurulum/windows_utf8.manifest)
        endif()
    endforeach()
endif()
target_compile_options(engine_tests PRIVATE -ffp-contract=off) # sim belirlenimliligi (strict FP, plan C.1.5)
target_compile_definitions(engine_tests PRIVATE ENGINE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}" PHYSICS_GOLDEN_HASH=${ENGINE_PHYSICS_GOLDEN_HASH}ull)
target_compile_options(engine_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}>)

# --- Android NativeActivity host: libtulparengine.so (testler + demo ayni surecte) ---
# adb shell'den GPU yok (vkEnumeratePhysicalDevices = 0, SELinux/HAL); APK sureci gerekir.
# Paketleme/kosum: tools/android_run.sh
if(ANDROID)
  set(ENGINE_GLUE_DIR ${ANDROID_NDK}/sources/android/native_app_glue)
  add_library(tulparengine SHARED
      app/android_main.cpp
      app/demo_app.cpp
      app/demo_scene.cpp
      app/virtual_stick.cpp
      core/memory/alloc_gate_override.cpp
      ${ENGINE_GLUE_DIR}/android_native_app_glue.c
      ${ENGINE_TEST_SOURCES}
  )
  target_include_directories(tulparengine PRIVATE ${ENGINE_GLUE_DIR})
  target_compile_definitions(tulparengine PRIVATE ENGINE_TESTS_NO_MAIN=1
      ENGINE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}" PHYSICS_GOLDEN_HASH=${ENGINE_PHYSICS_GOLDEN_HASH}ull)
  target_compile_options(tulparengine PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off)
  target_link_libraries(tulparengine PRIVATE engine_content engine_renderer engine_sim engine_rhi engine_audio engine_core engine_mbedtls android log ${CMAKE_DL_LIBS})
  # AGDK Swappy (kare temposu, Apache-2.0): third_party/swappy/libs/<abi>/libswappy_static.a
  # (tools/fetch_swappy.sh, gitignore'lu). ENGINE_SWAPPY=ON ve lib varsa baglanir.
  option(ENGINE_SWAPPY "AGDK Swappy kare temposu (SwappyVk_queuePresent)" OFF)
  set(ENGINE_SWAPPY_LIB ${CMAKE_CURRENT_SOURCE_DIR}/third_party/swappy/libs/${ANDROID_ABI}/libswappy_static.a)
  if(ENGINE_SWAPPY AND EXISTS ${ENGINE_SWAPPY_LIB})
      target_include_directories(tulparengine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/swappy/include)
      target_compile_definitions(tulparengine PRIVATE ENGINE_SWAPPY=1)
      target_link_libraries(tulparengine PRIVATE ${ENGINE_SWAPPY_LIB})
      message(STATUS "engine: Swappy bagli (${ANDROID_ABI})")
  elseif(ENGINE_SWAPPY)
      message(WARNING "engine: ENGINE_SWAPPY=ON ama ${ENGINE_SWAPPY_LIB} yok (tools/fetch_swappy.sh)")
  endif()
  # --no-undefined: eksik sembol LINK'te dussun (cihazda UnsatisfiedLinkError degil);
  # 16 KB sayfa; glue'nun ANativeActivity_onCreate'i disari ver.
  target_link_options(tulparengine PRIVATE -Wl,--no-undefined -Wl,-z,max-page-size=16384 -u ANativeActivity_onCreate)

  # --- tulpar_engine_android: Tulpar oyununun (libtulpargame.so) motor tarafi ---
  # Kopru cekirdegi + NativeActivity host (android_main -> oyunun main'i) +
  # native_app_glue + Tulpar yapistiricisi (bridge/tulpar_kopru.cpp) + ABI
  # kilidi. tools/build_bridge_android.sh bunu ve libengine_*.a'lari eklenti
  # paketinin android/<abi>/ dizinine koyar (tulpar-ext.json link.android).
  #
  # 2026-10-02'ye (K303) kadar bu hedef TulparLang'in KAYNAK AGACINI istiyordu
  # (TULPAR_ROOT -> src/vm/vm.hpp): uretilmis VMValue bindingleri derleyicinin
  # deger yerlesimine baglaniyordu. Artik motor Tulpar tipi gormuyor; dis
  # bagimlilik yok, hedef her Android yapilandirmasinda kurulur.
  add_library(tulpar_engine_android STATIC
      bridge/engine_api.cpp
      bridge/android_host.cpp
      bridge/tulpar_kopru.cpp
      bridge/tulpar_abi.cpp
      app/virtual_stick.cpp
      core/memory/alloc_gate_override.cpp
      ${ENGINE_GLUE_DIR}/android_native_app_glue.c
  )
  target_include_directories(tulpar_engine_android PRIVATE ${ENGINE_GLUE_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(tulpar_engine_android PRIVATE ENGINE_SOURCE_DIR="/data/local/tmp/tulpar_engine")
  target_compile_options(tulpar_engine_android PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${ENGINE_CXX_OPTS}> -ffp-contract=off -Wno-deprecated-declarations)
  target_link_libraries(tulpar_engine_android PUBLIC engine_content engine_renderer engine_sim engine_rhi engine_audio engine_core android log ${CMAKE_DL_LIBS})
  add_dependencies(tulpar_engine_android engine_layer_check engine_bindings_check)
endif()
