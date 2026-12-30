cmake_minimum_required(VERSION 3.24)
project(qya_kantu LANGUAGES CXX)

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

set(QYA_KANTU_UI_LIBS
    qya_ui_base qya_ui_theme qya_ui_render qya_ui_layout qya_ui_window qya_ui_controls qya_ui_ext
)
set(QYA_KANTU_WIN_LIBS user32 gdi32 gdiplus imm32 comdlg32 shlwapi dwmapi shell32 comctl32 ole32 advapi32 bcrypt)

function(qya_kantu_dll target output_name)
    add_library(${target} SHARED ${ARGN})
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${output_name}")
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
endfunction()

qya_kantu_dll(qya_kantu_view "QYaKantu.View" "${CMAKE_CURRENT_SOURCE_DIR}/app/image_view.cpp")
target_link_libraries(qya_kantu_view PUBLIC ${QYA_KANTU_UI_LIBS})

qya_kantu_dll(qya_kantu_shell "QYaKantu.Shell" "${CMAKE_CURRENT_SOURCE_DIR}/app/kantu_host.cpp")
target_link_libraries(qya_kantu_shell PUBLIC qya_kantu_view ${QYA_KANTU_UI_LIBS} PRIVATE ${QYA_KANTU_WIN_LIBS})

set(QYA_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/qya-view-plate.ico")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc.in" "${CMAKE_BINARY_DIR}/resources/app.rc" @ONLY)
set(QYA_APP_RC "${CMAKE_BINARY_DIR}/resources/app.rc")
add_executable(qya_kantu WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/app/main.cpp" "${QYA_APP_RC}")
set_target_properties(qya_kantu PROPERTIES OUTPUT_NAME "QYaKantu")
target_link_libraries(qya_kantu PRIVATE qya_kantu_shell qya_kantu_view ${QYA_KANTU_UI_LIBS} ${QYA_KANTU_WIN_LIBS})