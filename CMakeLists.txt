cmake_minimum_required(VERSION 3.16)
project(wallpaper-engine-studio LANGUAGES CXX)

set(CMAKE_AUTOMOC ON) # ÖNEMLİ (Q_OBJECT makroları için Qt'nin moc aracını tetikler)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Derleme türü belirtilmezse optimize edilmiş Release (Debug -O0 ile partikül/ses/doku döngüleri çok yavaştı)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Derleme türü" FORCE)
endif()
# Bu makinenin işlemcisine özel komutlar (SSE4/AVX...). Binary başka bir bilgisayara taşınacaksa OFF yapın.
option(WE_NATIVE "Bu işlemciye özel optimizasyon (-march=native)" ON)
# Bağlama zamanı optimizasyonu (LTO): derleme birimleri arası satır içi açma
include(CheckIPOSupported)
check_ipo_supported(RESULT WE_IPO_OK OUTPUT WE_IPO_MSG LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Gui Qml Quick Quick3D Multimedia Network WebEngineCore WebEngineQuick ShaderTools)
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate) # rhi/qshader.h: özel partikül shader yansıması
find_package(LayerShellQt REQUIRED) # Wayland (Hyprland/wlroots) background katmanı için
find_package(ZLIB REQUIRED) # .tex içindeki sıkıştırılmış (deflate) texture'lar için

add_executable(wallpaper-engine-studio 
    main.cpp
    we_particles.h
    we_particles.cpp
    we_puppet.h
    we_puppet.cpp
    we_audio.h
    we_audio.cpp
    we_media.h
    we_media.cpp
    we_scenescript.h
    we_scenescript.cpp
    we_frameclock.h
    we_globalcursor.h
    we_performance.h
    we_performance.cpp
    we_audiotexture.h
    we_audiotexture.cpp
    we_model.h
    we_model.cpp
    we_scene3d.h
    we_scene3d.cpp
    we_texture.h
    we_texture.cpp
)

# WeParticles item'ının shader'ları (derlemede .qsb'ye çevrilip kaynaklara gömülür)
qt_add_shaders(wallpaper-engine-studio "we_particle_shaders"
    PREFIX "/shaders"
    FILES weparticle.vert weparticle.frag bloom_bright.frag bloom_blur.frag bloom_combine.frag layer_base.frag layer_blend.frag weparticle_refract.vert weparticle_refract.frag
)

target_link_libraries(wallpaper-engine-studio PRIVATE
    Qt6::Gui
    Qt6::GuiPrivate
    Qt6::Qml
    Qt6::Quick
    Qt6::Quick3D
    Qt6::Multimedia
    Qt6::Network
    Qt6::WebEngineCore
    Qt6::WebEngineQuick
    LayerShellQt::Interface
    ZLIB::ZLIB
)

if(CMAKE_BUILD_TYPE MATCHES "Release|RelWithDebInfo")
    if(WE_IPO_OK)
        set_property(TARGET wallpaper-engine-studio PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()
    if(WE_NATIVE)
        target_compile_options(wallpaper-engine-studio PRIVATE -march=native)
    endif()
    # Matematik: errno yazmayan sqrt/pow vb. (fast-math DEĞİL; NaN/inf anlamları korunur)
    target_compile_options(wallpaper-engine-studio PRIVATE -fno-math-errno)
endif()

target_compile_definitions(wallpaper-engine-studio PRIVATE WE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

include(GNUInstallDirs)
install(TARGETS wallpaper-engine-studio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES main.qml SettingsWindow.qml WallpaperOutput.qml SceneLayerDelegate.qml translations.js
        DESTINATION ${CMAKE_INSTALL_DATADIR}/wallpaper-engine-studio)
install(FILES packaging/wallpaper-engine-studio.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/wallpaper-engine-studio)

# Shader transpile/derleme toplu testi (GUI yok, offscreen)
add_executable(shader_batch shader_batch.cpp)
target_link_libraries(shader_batch PRIVATE Qt6::Gui Qt6::Qml ZLIB::ZLIB)
