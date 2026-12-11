cmake_minimum_required(VERSION 3.24)

# The version. The release pipeline passes the one of the tag instead
# (v1.2.3 -> -DGLIMPSE_RELEASE_VERSION=1.2.3).
set(GLIMPSE_VERSION 1.7.0)
if(GLIMPSE_RELEASE_VERSION)
    set(GLIMPSE_VERSION ${GLIMPSE_RELEASE_VERSION})
endif()
project(glimpse VERSION ${GLIMPSE_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Qt is looked up first: a missing component (or a missing system package Qt
# itself needs, such as the OpenGL headers on Linux) then fails here with a
# clear message, and the third-party projects below reuse this Qt.
# Multimedia: screen recording (QScreenCapture, QVideoFrameInput: Qt 6.8+).
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Svg Concurrent Network Multimedia LinguistTools)
if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus) # Wayland screenshot portal
endif()

# Third-party code comes before qt_standard_project_setup() so Qt's
# AUTOMOC/AUTOUIC (enabled there) do not reach into its sources. Each
# dependency uses an installed package when CMake finds one (e.g. Linux
# distros) and otherwise downloads a pinned release.
include(FetchContent)
set(BUILD_SHARED_LIBS OFF)

# QR code / barcode decoding: ZXing-C++ (Apache-2.0), readers only.
set(ZXING_READERS ON CACHE BOOL "" FORCE)
set(ZXING_WRITERS OFF CACHE STRING "" FORCE)
set(ZXING_C_API OFF CACHE BOOL "" FORCE)
set(ZXING_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZXING_BLACKBOX_TESTS OFF CACHE BOOL "" FORCE)
set(ZXING_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(ZXING_PYTHON_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ZXing
    URL https://github.com/zxing-cpp/zxing-cpp/archive/refs/tags/v3.1.1.tar.gz
    URL_HASH SHA256=7286b1e6ade66fe82b7c8208b4595deeb55d6486b410834fdc65702f46650542
    FIND_PACKAGE_ARGS 2.2 CONFIG
)
FetchContent_MakeAvailable(ZXing)
if(zxing_SOURCE_DIR)
    # Only the library we link is built, not its other targets.
    set_property(DIRECTORY ${zxing_SOURCE_DIR} PROPERTY EXCLUDE_FROM_ALL TRUE)
endif()

# Single instance: KDSingleApplication (MIT, KDAB). A second start hands over
# to the running Glimpse, which owns the global hotkeys and the tray icon.
set(KDSingleApplication_QT6 ON CACHE BOOL "" FORCE)
set(KDSingleApplication_STATIC ON CACHE BOOL "" FORCE)
set(KDSingleApplication_EXAMPLES OFF CACHE BOOL "" FORCE)
set(KDSingleApplication_TESTS OFF CACHE BOOL "" FORCE)
set(KDSingleApplication_DOCS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(KDSingleApplication
    URL https://github.com/KDAB/KDSingleApplication/releases/download/v1.2.1/kdsingleapplication-1.2.1.tar.gz
    URL_HASH SHA256=e3254ce9dc5ecf6d61ef83264bc61d486a307f0e3c9ed1bb2176f068cdbcbe09
    FIND_PACKAGE_ARGS NAMES KDSingleApplication-qt6
)
FetchContent_MakeAvailable(KDSingleApplication)
if(kdsingleapplication_SOURCE_DIR)
    set_property(DIRECTORY ${kdsingleapplication_SOURCE_DIR} PROPERTY EXCLUDE_FROM_ALL TRUE)
endif()

# Zip archives (plugins): miniz (MIT), the amalgamated release.
FetchContent_Declare(miniz
    URL https://github.com/richgel999/miniz/releases/download/3.0.2/miniz-3.0.2.zip
    URL_HASH SHA256=ada38db0b703a56d3dd6d57bf84a9c5d664921d870d8fea4db153979fb5332c5
    SOURCE_SUBDIR none # no CMake project in it: built below
)
FetchContent_MakeAvailable(miniz)
enable_language(C)
add_library(glimpse_miniz STATIC ${miniz_SOURCE_DIR}/miniz.c)
target_include_directories(glimpse_miniz PUBLIC ${miniz_SOURCE_DIR})
# Files of any size (zip64); no stdio: Glimpse reads and writes through Qt.
target_compile_definitions(glimpse_miniz PUBLIC MINIZ_NO_STDIO)
set_target_properties(glimpse_miniz PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Shown in the About window.
set(GLIMPSE_GITHUB_URL "https://github.com/ChickenSeller/glimpse" CACHE STRING "Glimpse's source repository")
set(GLIMPSE_HOMEPAGE_URL "https://pages.yanlei.org/kaguya/glimpse/" CACHE STRING "Glimpse's homepage")
# Where Glimpse looks for updates (written with the homepage, see .gitlab-ci.yml).
set(GLIMPSE_UPDATE_URL "${GLIMPSE_HOMEPAGE_URL}update.json" CACHE STRING "Glimpse's update information")
set(GLIMPSE_PLUGINS_URL "${GLIMPSE_HOMEPAGE_URL}plugins.json" CACHE STRING "The latest version of each plugin")
# Anonymous usage statistics (src/update/UsageStats.h) go to this Matomo site;
# an empty site ID builds Glimpse without them. Not cached, so a changed value
# reaches existing build folders too; -D on the command line still overrides.
if(NOT DEFINED GLIMPSE_MATOMO_URL)
    set(GLIMPSE_MATOMO_URL "https://tj.yanlei.org/matomo.php")
endif()
if(NOT DEFINED GLIMPSE_MATOMO_SITE_ID)
    set(GLIMPSE_MATOMO_SITE_ID "3")
endif()

# Forum build, for the release on the 52pojie forum, whose rules forbid
# update prompts and web addresses in an app: no update check at start and
# no update mode to choose (Settings > General > Update now stays, and
# installs the regular build), no usage statistics, and no links in the
# About window. Windows only; the package is Glimpse-<version>-windows-x64-52pojie.zip.
option(GLIMPSE_FORUM_BUILD "Build without automatic updates, statistics or links (52pojie forum)" OFF)
if(GLIMPSE_FORUM_BUILD)
    set(GLIMPSE_MATOMO_URL "")
    set(GLIMPSE_MATOMO_SITE_ID "")
endif()

# Engine plugins: versions, and how they are laid out and packed.
include(cmake/Plugins.cmake)

# Text recognition engines (Windows OCR needs nothing extra).
option(GLIMPSE_WITH_TESSERACT "Build the Tesseract OCR engine" ON)
option(GLIMPSE_WITH_PADDLEOCR "Build the PaddleOCR engine (ONNX Runtime)" ON)
if(GLIMPSE_WITH_TESSERACT)
    include(cmake/Tesseract.cmake)
endif()
if(GLIMPSE_WITH_PADDLEOCR)
    include(cmake/OnnxRuntime.cmake)
endif()

# Local (offline) translation.
option(GLIMPSE_WITH_LLAMA "Build local translation with llama.cpp" ON)
if(GLIMPSE_WITH_LLAMA)
    include(cmake/Llama.cmake)
endif()

# Firefox's offline translation engine (needs Visual Studio on Windows).
option(GLIMPSE_WITH_BERGAMOT "Build Firefox's translation engine (Bergamot)" ON)
if(GLIMPSE_WITH_BERGAMOT)
    include(cmake/Bergamot.cmake)
endif()

# Annotation editor.
include(cmake/ImageAnnotator.cmake)

qt_standard_project_setup()
# Windows gets a portable layout: glimpse.exe at the top of the install tree,
# with DLLs, plugin folders and translations beside it (windeployqt's layout).
if(WIN32)
    set(GLIMPSE_INSTALL_BINDIR ".")
else()
    set(GLIMPSE_INSTALL_BINDIR ${CMAKE_INSTALL_BINDIR})
endif()
set(CMAKE_AUTORCC ON)

# --- OCR engines --------------------------------------------------------------
# A library of its own so tools/tests can run the engines without the UI.
qt_add_library(glimpse_ocr STATIC
    src/app/Language.cpp
    src/app/Language.h
    src/app/SettingsStore.cpp
    src/app/SettingsStore.h
    src/ocr/ModelStore.cpp
    src/ocr/ModelStore.h
    src/ocr/OcrEngine.cpp
    src/ocr/OcrEngine.h
    src/ocr/Paragraphs.cpp
    src/ocr/Paragraphs.h
    src/ocr/Typesetter.cpp
    src/ocr/Typesetter.h
    src/plugins/PluginStore.cpp
    src/plugins/PluginStore.h
)
target_include_directories(glimpse_ocr PUBLIC src)
target_link_libraries(glimpse_ocr PUBLIC Qt6::Widgets Qt6::Concurrent Qt6::Network)
target_link_libraries(glimpse_ocr PRIVATE glimpse_miniz)
# Downloads are also tried from this mirror (see ModelStore.h); users can
# change it in Settings > General.
set(GLIMPSE_DOWNLOAD_MIRROR "https://pages.yanlei.org/glimpse-mirror" CACHE STRING "Mirror of Glimpse's downloads")
target_compile_definitions(glimpse_ocr PRIVATE GLIMPSE_DOWNLOAD_MIRROR="${GLIMPSE_DOWNLOAD_MIRROR}")

if(WIN32)
    # Windows' built-in OCR (Windows.Media.Ocr), driven through its WinRT ABI.
    target_sources(glimpse_ocr PRIVATE src/ocr/WindowsOcrEngine.cpp src/ocr/WindowsOcrEngine.h)
    target_link_libraries(glimpse_ocr PRIVATE runtimeobject)
    target_compile_definitions(glimpse_ocr PRIVATE GLIMPSE_HAVE_WINDOWS_OCR)
endif()

# Tesseract is in a library of its own (the engine plugin), loaded at run
# time through its C interface: tesseract/glimpse_tesseract.h.
if(GLIMPSE_TESSERACT_TARGET)
    target_sources(glimpse_ocr PRIVATE src/ocr/TesseractEngine.cpp src/ocr/TesseractEngine.h)
    target_include_directories(glimpse_ocr PRIVATE tesseract)
    target_compile_definitions(glimpse_ocr PRIVATE GLIMPSE_HAVE_TESSERACT)

    add_library(glimpse-tesseract SHARED tesseract/glimpse_tesseract.cpp tesseract/glimpse_tesseract.h)
    target_link_libraries(glimpse-tesseract PRIVATE ${GLIMPSE_TESSERACT_TARGET})
    target_compile_definitions(glimpse-tesseract PRIVATE GLIMPSE_TESSERACT_BUILD)
    set_target_properties(glimpse-tesseract PROPERTIES CXX_VISIBILITY_PRESET hidden)
    if(WIN32)
        set_target_properties(glimpse-tesseract PROPERTIES PREFIX "")
    else()
        # libglimpse-tesseract.so beside the executable, finding its
        # Tesseract the system's way.
        set_target_properties(glimpse-tesseract PROPERTIES PREFIX "lib" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    endif()
endif()

if(GLIMPSE_ORT_INCLUDE_DIR)
    target_sources(glimpse_ocr PRIVATE src/ocr/PaddleOcrEngine.cpp src/ocr/PaddleOcrEngine.h)
    target_include_directories(glimpse_ocr PRIVATE ${GLIMPSE_ORT_INCLUDE_DIR})
    target_compile_definitions(glimpse_ocr PRIVATE GLIMPSE_HAVE_PADDLE)
endif()

# --- application --------------------------------------------------------------
# Everything but main(), in a library that glimpse and glimpse-site-shots
# (tests/SiteShots.cpp) both link.
qt_add_library(glimpse_app STATIC
    src/app/AboutDialog.cpp
    src/app/AboutDialog.h
    src/app/AboutDialog.ui
    src/app/AppIcon.cpp
    src/app/AppIcon.h
    src/app/AppSettings.cpp
    src/app/AppSettings.h
    src/app/Autostart.cpp
    src/app/Autostart.h
    src/app/CaptureController.cpp
    src/app/CaptureController.h
    src/app/CaptureMode.h
    src/app/CaptureToolbar.cpp
    src/app/CaptureToolbar.h
    src/app/CaptureToolbar.ui
    src/app/DelayCountdown.cpp
    src/app/DelayCountdown.h
    src/app/TintedIcon.cpp
    src/app/TintedIcon.h

    src/capture/CursorCapture.h
    src/capture/DesktopSnapshot.cpp
    src/capture/DesktopSnapshot.h
    src/capture/Platform.cpp
    src/capture/Platform.h
    src/capture/QtScreenGrabber.cpp
    src/capture/QtScreenGrabber.h
    src/capture/ScreenGrabber.cpp
    src/capture/ScreenGrabber.h
    src/capture/ScrollCaptureSession.cpp
    src/capture/ScrollCaptureSession.h
    src/capture/ScrollInput.h
    src/capture/ScrollStitcher.cpp
    src/capture/ScrollStitcher.h
    src/capture/WindowList.h

    src/hotkey/GlobalHotkeys.h

    src/overlay/RegionSelector.cpp
    src/overlay/RegionSelector.h

    src/pin/PinWindow.cpp
    src/pin/PinWindow.h

    src/ruler/RulerWindow.cpp
    src/ruler/RulerWindow.h

    src/whiteboard/WhiteboardCanvas.cpp
    src/whiteboard/WhiteboardCanvas.h
    src/whiteboard/WhiteboardToolbar.cpp
    src/whiteboard/WhiteboardToolbar.h
    src/whiteboard/WhiteboardToolbar.ui

    src/plugins/PluginCatalog.cpp
    src/plugins/PluginCatalog.h
    src/plugins/PluginsPage.cpp
    src/plugins/PluginsPage.h
    src/update/Updater.cpp
    src/update/Updater.h
    src/update/UsageStats.cpp
    src/update/UsageStats.h

    src/editor/AnnotatorWindow.cpp
    src/editor/AnnotatorWindow.h
    src/editor/AnnotatorWindow.ui
    src/editor/CanvasRulers.cpp
    src/editor/CanvasRulers.h
    src/color/ColorResultDialog.cpp
    src/color/ColorResultDialog.h
    src/color/ColorResultDialog.ui

    src/editor/CaptureCanvas.cpp
    src/editor/CaptureCanvas.h
    src/editor/EditorWindow.cpp
    src/editor/EditorWindow.h
    src/editor/EditorWindow.ui
    src/editor/ImageActions.cpp
    src/editor/ImageActions.h

    src/ocr/OcrResultDialog.cpp
    src/ocr/OcrResultDialog.h
    src/ocr/OcrResultDialog.ui

    src/qr/BarcodeScanner.cpp
    src/qr/BarcodeScanner.h
    src/qr/QrResultDialog.cpp
    src/qr/QrResultDialog.h
    src/qr/QrResultDialog.ui

    src/record/AudioTrack.cpp
    src/record/AudioTrack.h
    src/record/InputMonitor.h
    src/record/KeyboardOverlay.cpp
    src/record/KeyboardOverlay.h
    src/record/RecordingDoneDialog.cpp
    src/record/RecordingDoneDialog.h
    src/record/RecordingDoneDialog.ui
    src/record/RecordingPanel.ui
    src/record/RecordingSession.cpp
    src/record/MicrophoneCapture.cpp
    src/record/MicrophoneCapture.h
    src/record/RecordingSession.h
    src/record/ScreenRecorder.cpp
    src/record/ScreenRecorder.h

    src/settings/HotkeyEdit.cpp
    src/settings/HotkeyEdit.h
    src/settings/SettingsDialog.cpp
    src/settings/SettingsDialog.h
    src/settings/SettingsDialog.ui

    src/translate/FirefoxTranslation.cpp
    src/translate/FirefoxTranslation.h
    src/translate/LocalModel.cpp
    src/translate/LocalModel.h
    src/translate/Translator.cpp
    src/translate/Translator.h
)

target_include_directories(glimpse_app PUBLIC src)
target_compile_definitions(glimpse_app PUBLIC GLIMPSE_VERSION="${PROJECT_VERSION}"
    GLIMPSE_GITHUB_URL="${GLIMPSE_GITHUB_URL}" GLIMPSE_HOMEPAGE_URL="${GLIMPSE_HOMEPAGE_URL}"
    GLIMPSE_UPDATE_URL="${GLIMPSE_UPDATE_URL}"
    GLIMPSE_PLUGINS_URL="${GLIMPSE_PLUGINS_URL}"
    GLIMPSE_MATOMO_URL="${GLIMPSE_MATOMO_URL}" GLIMPSE_MATOMO_SITE_ID="${GLIMPSE_MATOMO_SITE_ID}")
if(GLIMPSE_FORUM_BUILD)
    target_compile_definitions(glimpse_app PUBLIC GLIMPSE_FORUM_BUILD)
endif()

# The icons are in each program's own resources (a static library's would
# need initializing by hand).
qt_add_executable(glimpse src/main.cpp resources/glimpse.qrc)
target_link_libraries(glimpse PRIVATE glimpse_app)

# glimpse-site-shots: renders the windows the homepage and the guide show, in
# each UI language, into PNG files (run by tools/site-shots.sh).
qt_add_executable(glimpse-site-shots tests/SiteShots.cpp resources/glimpse.qrc)
target_link_libraries(glimpse-site-shots PRIVATE glimpse_app)

# UI translations, compiled to .qm and embedded under :/i18n. Refresh the .ts
# files after changing UI strings with: cmake --build <dir> --target update_translations
qt_add_translations(TARGETS glimpse glimpse-site-shots
    SOURCE_TARGETS glimpse glimpse_app glimpse_ocr
    # Platform-only sources with UI strings, scanned on every platform: else
    # updating on one marks the other's translations obsolete, and they drop
    # out of the .qm files.
    SOURCES
        src/capture/PortalScreenGrabber.cpp
        src/capture/PortalScreenGrabber.h
        src/ocr/WindowsOcrEngine.cpp
        src/ocr/WindowsOcrEngine.h
        src/record/ScreenCastCapture.cpp
        src/record/ScreenCastCapture.h
        src/record/SystemAudioCapture_pipewire.cpp
        src/record/SystemAudioCapture_stub.cpp
        src/record/SystemAudioCapture_win.cpp
    TS_FILES
        translations/glimpse_zh_CN.ts
        translations/glimpse_ja.ts
)

# Svg: the SVG icon engine plugin that renders the Material Symbols icons.
target_link_libraries(glimpse_app PUBLIC glimpse_ocr Qt6::Widgets Qt6::Svg Qt6::Concurrent Qt6::Multimedia Qt6::Network ZXing::ZXing
                                      KDAB::kdsingleapplication ${GLIMPSE_ANNOTATOR_TARGET})

# Window/object picking and global hotkeys: Win32 only so far.
if(WIN32)
    # The file's icon and version details.
    enable_language(RC)
    configure_file(resources/glimpse.rc.in ${CMAKE_CURRENT_BINARY_DIR}/glimpse.rc @ONLY)
    target_sources(glimpse PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/glimpse.rc)
    target_sources(glimpse_app PRIVATE
        src/capture/CursorCapture_win.cpp
        src/capture/ScrollInput_win.cpp
        src/capture/WindowList_win.cpp
        src/hotkey/GlobalHotkeys_win.cpp
        src/record/InputMonitor_win.cpp
    )
    target_link_libraries(glimpse_app PUBLIC dwmapi)
else()
    target_sources(glimpse_app PRIVATE
        src/capture/CursorCapture_stub.cpp
        src/capture/ScrollInput_stub.cpp
        src/capture/WindowList_stub.cpp
        src/record/InputMonitor_stub.cpp
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(glimpse_app PRIVATE src/hotkey/GlobalHotkeys_gnome.cpp) # GNOME custom shortcuts
    else()
        target_sources(glimpse_app PRIVATE src/hotkey/GlobalHotkeys_stub.cpp)
    endif()
endif()

# Linux: Wayland screenshots go through xdg-desktop-portal over D-Bus.
if(UNIX AND NOT APPLE)
    target_sources(glimpse_app PRIVATE
        src/capture/PortalScreenGrabber.cpp
        src/capture/PortalScreenGrabber.h
    )
    target_link_libraries(glimpse_app PUBLIC Qt6::DBus)
    target_compile_definitions(glimpse_app PUBLIC GLIMPSE_HAVE_PORTAL)

    # Wayland recordings with the pointer: the ScreenCast portal and PipeWire
    # directly (libpipewire-0.3-dev). Without it, QScreenCapture records
    # without the pointer.
    find_package(PkgConfig)
    if(PkgConfig_FOUND)
        pkg_check_modules(PIPEWIRE IMPORTED_TARGET libpipewire-0.3)
    endif()
    if(PIPEWIRE_FOUND)
        target_sources(glimpse_app PRIVATE src/record/ScreenCastCapture.cpp src/record/ScreenCastCapture.h)
        target_link_libraries(glimpse_app PUBLIC PkgConfig::PIPEWIRE)
        target_compile_definitions(glimpse_app PUBLIC GLIMPSE_HAVE_PIPEWIRE)
    else()
        message(WARNING "libpipewire-0.3 not found: Wayland recordings will not show the pointer "
                        "and cannot record the sound played.")
    endif()
endif()

# What the computer plays, for recordings: WASAPI loopback, or PipeWire.
if(WIN32)
    set(GLIMPSE_SYSTEM_AUDIO src/record/SystemAudioCapture_win.cpp)
elseif(PIPEWIRE_FOUND)
    set(GLIMPSE_SYSTEM_AUDIO src/record/SystemAudioCapture_pipewire.cpp)
else()
    set(GLIMPSE_SYSTEM_AUDIO src/record/SystemAudioCapture_stub.cpp)
endif()
target_sources(glimpse_app PRIVATE src/record/SystemAudioCapture.h ${GLIMPSE_SYSTEM_AUDIO})

set_target_properties(glimpse PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
)

# The Firefox engine's C interface (the library itself is loaded at run time).
target_include_directories(glimpse_app PUBLIC bergamot)
if(GLIMPSE_BERGAMOT_LIBRARY)
    add_dependencies(glimpse glimpse_bergamot)
    if(WIN32)
        glimpse_engine_plugin(translate-firefox NAME "Firefox translation engine (Bergamot)"
                              FILES "${GLIMPSE_BERGAMOT_LIBRARY}" DEPENDS glimpse_bergamot)
    else()
        add_custom_command(TARGET glimpse POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${GLIMPSE_BERGAMOT_LIBRARY}" "$<TARGET_FILE_DIR:glimpse>"
            VERBATIM)
    endif()
endif()

if(TARGET glimpse-tesseract)
    add_dependencies(glimpse glimpse-tesseract)
    if(WIN32)
        glimpse_engine_plugin(ocr-tesseract NAME "Tesseract engine"
                              FILES "$<TARGET_FILE:glimpse-tesseract>" DEPENDS glimpse-tesseract)
    endif()
endif()

# llama.cpp is loaded at run time from next to the executable; the build only
# needs its headers.
if(GLIMPSE_LLAMA_INCLUDE_DIRS)
    target_include_directories(glimpse_app PUBLIC ${GLIMPSE_LLAMA_INCLUDE_DIRS})
    target_compile_definitions(glimpse_app PUBLIC GLIMPSE_HAVE_LLAMA)
endif()
# On Windows the engines' libraries are plugins; elsewhere they live next to
# the executable, where Glimpse looks for them when no plugin is installed.
if(WIN32)
    if(GLIMPSE_LLAMA_RUNTIME_FILES)
        glimpse_engine_plugin(translate-llama NAME "Local translation engine (llama.cpp)"
                              FILES ${GLIMPSE_LLAMA_RUNTIME_FILES})
    endif()
    if(GLIMPSE_ORT_RUNTIME_FILES)
        glimpse_engine_plugin(ocr-paddle NAME "PaddleOCR engine (ONNX Runtime)" FILES ${GLIMPSE_ORT_RUNTIME_FILES})
    endif()
    glimpse_plugin_zips()
else()
    foreach(_lib IN LISTS GLIMPSE_LLAMA_RUNTIME_FILES GLIMPSE_ORT_RUNTIME_FILES)
        add_custom_command(TARGET glimpse POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lib}" "$<TARGET_FILE_DIR:glimpse>"
            VERBATIM)
    endforeach()
endif()

# The in-tree kImageAnnotator/kColorPicker DLLs and the editor's translations
# (loaded from translations/ next to the executable by Language::apply).
foreach(_lib IN LISTS GLIMPSE_ANNOTATOR_RUNTIME)
    add_custom_command(TARGET glimpse POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${_lib}>" "$<TARGET_FILE_DIR:glimpse>"
        VERBATIM)
endforeach()
if(GLIMPSE_ANNOTATOR_QM_DIR)
    add_dependencies(glimpse translations) # kImageAnnotator's .qm target
    foreach(_lang zh_CN ja)
        set(_qm "${GLIMPSE_ANNOTATOR_QM_DIR}/kImageAnnotator_${_lang}.qm")
        add_custom_command(TARGET glimpse POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:glimpse>/translations"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_qm}" "$<TARGET_FILE_DIR:glimpse>/translations"
            VERBATIM)
    endforeach()
endif()

# --- tools ----------------------------------------------------------------------
# glimpse-ocr-test: renders sample text and runs every OCR engine on it.
qt_add_executable(glimpse-ocr-test tests/OcrSmokeTest.cpp)
target_link_libraries(glimpse-ocr-test PRIVATE glimpse_ocr)

# glimpse-plugin-test: a plugin's round trip through a zip (see the file).
qt_add_executable(glimpse-plugin-test tests/PluginTest.cpp)
target_link_libraries(glimpse-plugin-test PRIVATE glimpse_ocr)

# glimpse-stitch-test: checks scroll-capture stitching on synthetic pages.
qt_add_executable(glimpse-stitch-test tests/ScrollStitcherTest.cpp src/capture/ScrollStitcher.cpp)
target_include_directories(glimpse-stitch-test PRIVATE src)
target_link_libraries(glimpse-stitch-test PRIVATE Qt6::Gui)

# glimpse-scroll-test: end-to-end scrolling capture on a window it owns
# (Windows only: needs wheel input injection). Moves the mouse while running.
if(WIN32)
    qt_add_executable(glimpse-scroll-test
        tests/ScrollCaptureTest.cpp
        src/app/TintedIcon.cpp
        src/capture/Platform.cpp
        src/capture/ScrollCaptureSession.cpp
        src/capture/ScrollInput_win.cpp
        src/capture/ScrollStitcher.cpp
        src/hotkey/GlobalHotkeys.h
        src/hotkey/GlobalHotkeys_win.cpp
    )
    target_include_directories(glimpse-scroll-test PRIVATE src)
    target_link_libraries(glimpse-scroll-test PRIVATE Qt6::Widgets dwmapi)
endif()

# glimpse-translate-test: local (llama.cpp) translation of sample text with
# the model the settings select (it must be downloaded already).
if(GLIMPSE_LLAMA_INCLUDE_DIRS)
    qt_add_executable(glimpse-translate-test
        tests/TranslateTest.cpp
        src/app/AppSettings.cpp
        src/translate/FirefoxTranslation.cpp
        src/translate/LocalModel.cpp
        src/translate/Translator.cpp
    )
    target_include_directories(glimpse-translate-test PRIVATE src bergamot ${GLIMPSE_LLAMA_INCLUDE_DIRS})
    target_compile_definitions(glimpse-translate-test PRIVATE GLIMPSE_HAVE_LLAMA)
    target_link_libraries(glimpse-translate-test PRIVATE glimpse_ocr Qt6::Widgets Qt6::Network Qt6::Concurrent)
endif()

# glimpse-record-test: records a few seconds of the screen to an MP4 and reads
# it back.
qt_add_executable(glimpse-record-test
    tests/RecordTest.cpp
    src/capture/DesktopSnapshot.cpp
    src/capture/Platform.cpp
    src/record/AudioTrack.cpp
    src/record/AudioTrack.h
    src/record/InputMonitor.h
    src/record/KeyboardOverlay.cpp
    src/record/KeyboardOverlay.h
    src/record/MicrophoneCapture.cpp
    src/record/MicrophoneCapture.h
    src/record/ScreenRecorder.cpp
    src/record/ScreenRecorder.h
    src/record/SystemAudioCapture.h
    ${GLIMPSE_SYSTEM_AUDIO}
)
if(WIN32)
    target_sources(glimpse-record-test PRIVATE src/capture/CursorCapture_win.cpp src/record/InputMonitor_win.cpp)
    target_link_libraries(glimpse-record-test PRIVATE dwmapi)
else()
    target_sources(glimpse-record-test PRIVATE src/capture/CursorCapture_stub.cpp src/record/InputMonitor_stub.cpp)
endif()
target_include_directories(glimpse-record-test PRIVATE src)
target_link_libraries(glimpse-record-test PRIVATE Qt6::Widgets Qt6::Multimedia)
if(PIPEWIRE_FOUND)
    target_sources(glimpse-record-test PRIVATE
        src/record/ScreenCastCapture.cpp src/record/ScreenCastCapture.h
        src/app/SettingsStore.cpp src/app/SettingsStore.h)
    target_link_libraries(glimpse-record-test PRIVATE PkgConfig::PIPEWIRE Qt6::DBus)
    target_compile_definitions(glimpse-record-test PRIVATE GLIMPSE_HAVE_PIPEWIRE)
endif()

# --- distribution -----------------------------------------------------------------
# Everything a user needs goes into the "glimpse" install component; the
# third-party projects' own install rules (headers, static libs, CMake configs)
# stay in other components and are not shipped.
#
#   cmake --install <build dir> --component glimpse --prefix <dir>   folder
#   cmake --build <build dir> --target package                         zip
#
# Build the Release configuration for this; a Debug build deploys debug Qt.
install(TARGETS glimpse
    BUNDLE DESTINATION . COMPONENT glimpse
    RUNTIME DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse
)
# The engines: plugins on Windows (the target plugin-zips), shipped along
# elsewhere.
if(NOT WIN32)
    install(FILES ${GLIMPSE_ORT_RUNTIME_FILES} DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse)
    install(FILES ${GLIMPSE_LLAMA_RUNTIME_FILES} DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse)
    if(TARGET glimpse-tesseract)
        set_target_properties(glimpse-tesseract PROPERTIES INSTALL_RPATH "$ORIGIN")
        install(TARGETS glimpse-tesseract LIBRARY DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse)
    endif()
endif()
# Glimpse's license and those of everything it ships (see THIRD_PARTY_NOTICES.md).
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse)
install(DIRECTORY licenses/ DESTINATION ${GLIMPSE_INSTALL_BINDIR}/licenses COMPONENT glimpse)
if(GLIMPSE_BERGAMOT_LIBRARY AND NOT WIN32)
    install(FILES ${GLIMPSE_BERGAMOT_LIBRARY} DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse)
endif()
set(_glimpse_extra_libs "")
foreach(_lib IN LISTS GLIMPSE_ANNOTATOR_RUNTIME)
    if(WIN32)
        install(FILES "$<TARGET_FILE:${_lib}>" DESTINATION ${GLIMPSE_INSTALL_BINDIR} COMPONENT glimpse)
    else()
        # Into lib/ beside Qt, with the soname link the executable asks for;
        # without it a copy installed in the system is found instead.
        set_target_properties(${_lib} PROPERTIES INSTALL_RPATH "$ORIGIN")
        install(TARGETS ${_lib} LIBRARY DESTINATION lib NAMELINK_SKIP COMPONENT glimpse)
    endif()
    list(APPEND _glimpse_extra_libs "$<TARGET_FILE:${_lib}>")
endforeach()
if(GLIMPSE_ANNOTATOR_QM_DIR)
    install(FILES "${GLIMPSE_ANNOTATOR_QM_DIR}/kImageAnnotator_zh_CN.qm" "${GLIMPSE_ANNOTATOR_QM_DIR}/kImageAnnotator_ja.qm"
            DESTINATION ${GLIMPSE_INSTALL_BINDIR}/translations COMPONENT glimpse)
endif()

# Qt's deployment (windeployqt on Windows): Qt DLLs, plugins (platform, SVG
# icons, TLS for model downloads), Qt's own translations and the MinGW runtime.
# The editor DLLs are scanned too, so the Qt modules they use come along.
qt_policy(SET QTP0008 NEW) # pass CONTENT through without re-evaluating it
set(_glimpse_deploy_libs "")
foreach(_lib IN LISTS _glimpse_extra_libs)
    string(APPEND _glimpse_deploy_libs " \"${_lib}\"")
endforeach()
if(WIN32)
    set(_glimpse_plugins_dir ".") # plugin folders beside the executable
else()
    set(_glimpse_plugins_dir [=[${QT_DEPLOY_PLUGINS_DIR}]=])
endif()
# Glimpse draws with the raster engine only: skip the 20 MB software OpenGL.
# Of Qt's own translations, only those of Glimpse's languages.
set(_glimpse_deploy_options "")
if(WIN32)
    set(_glimpse_deploy_options "DEPLOY_TOOL_OPTIONS --no-opengl-sw --translations en,ja,zh_CN")
else()
    # The deployment finds libraries through the files' runpaths, and the
    # installed executable's no longer leads to Qt: the Qt libraries only
    # Glimpse itself uses (Multimedia, and with it the FFmpeg plugin; Svg)
    # were left out. The built one still does; it is only scanned.
    set(_glimpse_deploy_options "ADDITIONAL_EXECUTABLES \"$<TARGET_FILE:glimpse>\"")
    # Not picked by the deployment: TLS through OpenSSL, for model downloads
    # (libssl itself comes from the system).
    install(FILES "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}/tls/libqopensslbackend.so"
            DESTINATION plugins/tls COMPONENT glimpse)
endif()
qt_generate_deploy_script(
    TARGET glimpse
    OUTPUT_SCRIPT GLIMPSE_DEPLOY_SCRIPT
    CONTENT "
qt_deploy_runtime_dependencies(
    EXECUTABLE \"${GLIMPSE_INSTALL_BINDIR}/$<TARGET_FILE_NAME:glimpse>\"
    ADDITIONAL_LIBRARIES${_glimpse_deploy_libs}
    BIN_DIR \"${GLIMPSE_INSTALL_BINDIR}\"
    PLUGINS_DIR \"${_glimpse_plugins_dir}\"
    ${_glimpse_deploy_options}
)
")
install(SCRIPT ${GLIMPSE_DEPLOY_SCRIPT} COMPONENT glimpse)

# Linux packages (.deb, .rpm): Glimpse with its Qt under /opt/glimpse, plus a
# menu entry, the icon and /usr/bin/glimpse outside it. Those go to absolute
# paths, hence an option the package build turns on.
option(GLIMPSE_LINUX_PACKAGE "Build the .deb and .rpm packages (installs to /opt/glimpse and /usr)" OFF)
set(GLIMPSE_PACKAGE_PREFIX /opt/glimpse)
if(GLIMPSE_LINUX_PACKAGE AND NOT WIN32)
    configure_file(resources/glimpse.desktop.in ${CMAKE_CURRENT_BINARY_DIR}/glimpse.desktop @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/glimpse.desktop DESTINATION /usr/share/applications COMPONENT glimpse)
    install(FILES resources/glimpse.svg DESTINATION /usr/share/icons/hicolor/scalable/apps COMPONENT glimpse)
    install(CODE "
        file(MAKE_DIRECTORY \"\$ENV{DESTDIR}/usr/bin\")
        file(CREATE_LINK ${GLIMPSE_PACKAGE_PREFIX}/bin/glimpse \"\$ENV{DESTDIR}/usr/bin/glimpse\" SYMBOLIC)
    " COMPONENT glimpse)
endif()

set(CPACK_PACKAGE_NAME "Glimpse")
set(CPACK_PACKAGE_VENDOR "Glimpse")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Screenshots, screen recording, text recognition and translation")
set(CPACK_PACKAGE_HOMEPAGE_URL "${GLIMPSE_HOMEPAGE_URL}")
set(CPACK_GENERATOR ZIP)
set(CPACK_COMPONENTS_ALL glimpse)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
# Unzips into one folder named after the package, not loose files.
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)
if(WIN32 AND GLIMPSE_FORUM_BUILD)
    set(CPACK_PACKAGE_FILE_NAME "Glimpse-${PROJECT_VERSION}-windows-x64-52pojie")
elseif(WIN32)
    set(CPACK_PACKAGE_FILE_NAME "Glimpse-${PROJECT_VERSION}-windows-x64")
else()
    set(CPACK_PACKAGE_FILE_NAME "Glimpse-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
endif()

if(GLIMPSE_LINUX_PACKAGE AND NOT WIN32)
    set(CPACK_GENERATOR DEB RPM)
    # Installed with DESTDIR for the files outside the prefix, which then
    # comes from CPACK_INSTALL_PREFIX.
    set(CPACK_SET_DESTDIR ON)
    set(CPACK_INSTALL_PREFIX ${GLIMPSE_PACKAGE_PREFIX})
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY OFF)
    # Only the "glimpse" component, in one package.
    set(CPACK_DEB_COMPONENT_INSTALL ON)
    set(CPACK_RPM_COMPONENT_INSTALL ON)
    # The bundled Qt and engines are found by their runpaths; libssl is
    # loaded at run time; gsettings and dconf set up the GNOME hotkeys.
    set(CPACK_DEBIAN_PACKAGE_NAME glimpse)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Kaguya")
    set(CPACK_DEBIAN_PACKAGE_SECTION graphics)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS
        ${GLIMPSE_PACKAGE_PREFIX}/lib ${GLIMPSE_PACKAGE_PREFIX}/bin)
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "libssl3 | libssl3t64")
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libglib2.0-bin, dconf-cli")
    set(CPACK_RPM_PACKAGE_NAME glimpse)
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    set(CPACK_RPM_PACKAGE_LICENSE MIT)
    set(CPACK_RPM_PACKAGE_GROUP "Applications/Multimedia")
    set(CPACK_RPM_PACKAGE_RELOCATABLE OFF)
    set(CPACK_RPM_PACKAGE_REQUIRES "libssl.so.3()(64bit)")
    set(CPACK_RPM_PACKAGE_SUGGESTS "glib2, dconf")
    # The bundled libraries neither satisfy nor add requirements; the
    # system's ones the package needs are still found automatically.
    set(CPACK_RPM_SPEC_MORE_DEFINE "
%global __provides_exclude_from ^${GLIMPSE_PACKAGE_PREFIX}/.*$
%global __requires_exclude ^(libQt6.*|libicu(data|i18n|uc)|libav(codec|device|filter|format|util)|libsw(resample|scale)|libkImageAnnotator|libkColorPicker|libonnxruntime|libllama|libggml.*)\\\\.so.*$
%define debug_package %{nil}
%define _build_id_links none
")
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /opt /usr/share/applications /usr/share/icons /usr/share/icons/hicolor
        /usr/share/icons/hicolor/scalable /usr/share/icons/hicolor/scalable/apps)
endif()
include(CPack)
