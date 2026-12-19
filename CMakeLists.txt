# +---------------------------------------------------------------------+
# | EN  Configures the WTL client build and stages the Release runtime. |
# | UK  Налаштовує збірку клієнта WTL і формує комплект Release.        |
# +---------------------------------------------------------------------+
cmake_minimum_required(VERSION 3.21)
project(OnlyTorrentCpp LANGUAGES CXX RC)

set(BASE_PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/../Only Torrent" CACHE PATH "Reference project with Boost headers and libtorrent licenses")
set(LIBTORRENT_SDK "${CMAKE_CURRENT_SOURCE_DIR}/.deps/libtorrent-1.2.19" CACHE PATH "Prebuilt upstream libtorrent x64 SDK")
set(WTL_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/.deps/WTL-main/Include" CACHE PATH "WTL headers")
set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/out" CACHE PATH "Runnable builds" FORCE)

add_library(otorrent_engine STATIC src/engine/TorrentSession.cpp src/engine/TorrentSource.cpp
    src/engine/DownloadPlan.cpp src/commands/TaskImport.cpp
    src/storage/TaskStore.cpp)
target_compile_features(otorrent_engine PUBLIC cxx_std_17)
set_property(TARGET otorrent_engine PROPERTY MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
target_compile_options(otorrent_engine PRIVATE /utf-8 /W4 /EHsc)
target_compile_definitions(otorrent_engine PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    TORRENT_LINKING_SHARED BOOST_ALL_NO_LIB BOOST_ASIO_ENABLE_CANCELIO)
target_include_directories(otorrent_engine SYSTEM PRIVATE
    "${LIBTORRENT_SDK}/include" "${BASE_PROJECT}/deps/boost_1_78_0")
target_link_libraries(otorrent_engine PUBLIC "${LIBTORRENT_SDK}/lib/torrent-rasterbar.lib" ws2_32 ole32
    xmllite shlwapi shell32)

add_executable(otorrent WIN32
    src/app/Main.cpp
    src/updater/Launch.cpp
    src/commands/OpenTorrent.cpp
    src/commands/TorrentLink.cpp
    src/commands/ShellIntegration.cpp
    src/ui/MainWindow.cpp
    src/ui/MainWindowCommands.cpp
    src/ui/MainWindowUpdates.cpp
    src/ui/MainWindowSpeed.cpp
    src/ui/MainWindowTray.cpp
    src/ui/MainWindowFiles.cpp
    src/ui/MainWindowTasks.cpp
    src/ui/MainWindowTrackers.cpp
    src/ui/MainWindowPeers.cpp
    src/ui/PeerCountries.cpp
    src/ui/FormLayout.cpp
    src/ui/DarkControls.cpp
    src/ui/DarkMenu.cpp
    src/ui/Localization.cpp
    src/ui/ReferenceForms.cpp
    src/ui/ReferenceDialog.cpp
    src/ui/TransferProgress.cpp
    src/ui/TorrentFilePicker.cpp
    src/ui/TaskImportDialog.cpp
    resources/Client.rc
)
target_compile_features(otorrent PRIVATE cxx_std_17)
set_property(TARGET otorrent PROPERTY MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
target_compile_options(otorrent PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/EHsc>"
)
target_compile_definitions(otorrent PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN BOOST_ALL_NO_LIB)
set(CLIENT_VERSION_DIR "${CMAKE_CURRENT_BINARY_DIR}/version/$<CONFIG>")
add_custom_command(TARGET otorrent PRE_BUILD
    COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/version.ps1"
        -NextBuild -Header "${CLIENT_VERSION_DIR}/ClientVersion.h"
    COMMENT "Reserving Only Torrent build number"
    VERBATIM
)
target_include_directories(otorrent PRIVATE resources "${CLIENT_VERSION_DIR}")
target_include_directories(otorrent SYSTEM PRIVATE "${WTL_INCLUDE}" "${BASE_PROJECT}/deps/boost_1_78_0")
target_link_libraries(otorrent PRIVATE otorrent_engine comctl32 comdlg32 uxtheme dwmapi shell32 ole32 winhttp advapi32 crypt32)
add_custom_command(TARGET otorrent POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Languages"
        "$<TARGET_FILE_DIR:otorrent>/Languages"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources/peer-countries"
        "$<TARGET_FILE_DIR:otorrent>/peer-countries" VERBATIM)

function(add_engine_test target source)
    add_executable(${target} EXCLUDE_FROM_ALL ${source})
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /EHsc)
    target_link_libraries(${target} PRIVATE otorrent_engine)
endfunction()
add_engine_test(otorrent_tracker_test tests/TrackerAnnounce.cpp)
add_engine_test(otorrent_task_restore_test tests/TaskRestore.cpp)

set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
include(InstallRequiredSystemLibraries)
add_executable(otupdater WIN32 src/updater/Main.cpp)
target_compile_features(otupdater PRIVATE cxx_std_17)
target_compile_definitions(otupdater PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
set_property(TARGET otupdater PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
target_link_libraries(otupdater PRIVATE shell32 user32)
add_custom_command(TARGET otupdater POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/src/updater/otupdater.ps1"
        "$<TARGET_FILE_DIR:otupdater>/otupdater.ps1")
install(FILES src/updater/otupdater.ps1 DESTINATION Release CONFIGURATIONS Release)
install(TARGETS otorrent otupdater RUNTIME DESTINATION Release CONFIGURATIONS Release)
install(DIRECTORY Languages resources/peer-countries DESTINATION Release CONFIGURATIONS Release)
install(FILES "${LIBTORRENT_SDK}/bin/torrent-rasterbar.dll" ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS}
    DESTINATION Release CONFIGURATIONS Release)
install(FILES "${BASE_PROJECT}/third_party/bin/Win64/licenses/libtorrent-COPYING.txt"
              "${BASE_PROJECT}/third_party/bin/Win64/licenses/boost-LICENSE.txt"
              resources/icons/FLUENT-LICENSE.txt
    DESTINATION Release/licenses CONFIGURATIONS Release)
