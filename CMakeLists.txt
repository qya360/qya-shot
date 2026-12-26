cmake_minimum_required(VERSION 3.24)
project(qya_shot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive- /Zc:__cplusplus /external:anglebrackets /external:W0)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
endif()

if(NOT TARGET qya_ui_ext)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-viewer" "${CMAKE_BINARY_DIR}/_deps/qya-viewer" EXCLUDE_FROM_ALL)
endif()

file(GLOB QYA_SHOT_UI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/module/ui/*.cpp")
add_library(qya_shot_ui SHARED ${QYA_SHOT_UI_SOURCES})
set_target_properties(qya_shot_ui PROPERTIES OUTPUT_NAME "QYaShot.UI")
target_include_directories(qya_shot_ui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/module/ui"
)
target_link_libraries(qya_shot_ui PUBLIC
    qya_ui_base qya_ui_theme qya_ui_render qya_ui_window qya_ui_controls qya_ui_ext gdiplus)

if(NOT TARGET qya_core_base)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-core" "${CMAKE_BINARY_DIR}/_deps/qya-core" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET qya_platform_capture)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-platform" "${CMAKE_BINARY_DIR}/_deps/qya-platform" EXCLUDE_FROM_ALL)
endif()

set(QYA_SHOT_APP_LIBS
    qya_shot_ui
    qya_ui_base qya_ui_theme qya_ui_render qya_ui_layout qya_ui_window qya_ui_controls qya_ui_ext
    qya_core_base qya_core_settings
    qya_platform_win32 qya_platform_fs qya_platform_config qya_platform_capture qya_platform_ocr
)
set(QYA_SHOT_WIN_LIBS
    user32 gdi32 gdiplus imm32 shell32 ole32 oleaut32 advapi32 comctl32
    shlwapi dwmapi uiautomationcore windowsapp
)

add_library(qya_shot_shell SHARED "${CMAKE_CURRENT_SOURCE_DIR}/app/shot_host.cpp")
set_target_properties(qya_shot_shell PROPERTIES OUTPUT_NAME "QYaShot.Shell")
target_include_directories(qya_shot_shell PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(qya_shot_shell PUBLIC ${QYA_SHOT_APP_LIBS} PRIVATE ${QYA_SHOT_WIN_LIBS})

set(QYA_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/qya-shot-plate.ico")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc.in" "${CMAKE_BINARY_DIR}/resources/app.rc" @ONLY)
set(QYA_APP_RC "${CMAKE_BINARY_DIR}/resources/app.rc")
add_executable(qya_shot WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/app/main.cpp" "${QYA_APP_RC}")
set_target_properties(qya_shot PROPERTIES OUTPUT_NAME "QYaShot")
target_link_libraries(qya_shot PRIVATE qya_shot_shell ${QYA_SHOT_APP_LIBS} ${QYA_SHOT_WIN_LIBS})