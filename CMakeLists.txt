cmake_minimum_required(VERSION 3.20)
project(LCEUIEditor VERSION 1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)
if(MSVC)
	add_compile_options(/W3 /utf-8 /MP)
endif()

add_library(fuicore STATIC
	src/fui/Archive.cpp
	src/fui/FuiFile.cpp
	src/fui/FuiTypes.cpp
	src/fui/Image.cpp
	src/fui/Scene.cpp
	src/fui/StbImpl.cpp
	src/fui/TimelineEdit.cpp
	src/fui/Swf.cpp
	src/fui/Tessellate.cpp
	src/fui/Formats.cpp
	src/fui/Xui.cpp
)
target_include_directories(fuicore PUBLIC src/fui third_party/stb)

add_executable(LCEUIEditor WIN32
	src/main.cpp
	src/app/Document.cpp
	src/app/Editor.cpp
	src/app/Edits.cpp
	src/app/Library.cpp
	src/app/Util.cpp
	src/app/Scripts.cpp
	src/render/Renderer.cpp
	src/ui/Dialogs.cpp
	src/ui/Dock.cpp
	src/ui/FormPanel.cpp
	src/ui/MenuBar.cpp
	src/ui/Panel.cpp
	src/ui/Splash.cpp
	src/ui/StartPage.cpp
	src/ui/Icons.cpp
	src/ui/Theme.cpp
	src/ui/Tooltip.cpp
	src/panels/ActionsPanel.cpp
	src/panels/ArrangePanels.cpp
	src/panels/ColorPanels.cpp
	src/panels/LibraryPanel.cpp
	src/panels/OutputPanel.cpp
	src/panels/ProjectPanel.cpp
	src/panels/PropertiesPanel.cpp
	src/panels/StagePanel.cpp
	src/panels/TimelinePanel.cpp
	src/panels/ToolsPanel.cpp
	res/app.rc
	res/app.manifest
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/res/fonts/Mojangles.ttf")
	set_source_files_properties(res/app.rc PROPERTIES COMPILE_DEFINITIONS LCE_EMBED_FONTS)
endif()

target_include_directories(LCEUIEditor PRIVATE src res)
target_link_libraries(LCEUIEditor PRIVATE fuicore comctl32 gdiplus comdlg32 ole32 shell32 shlwapi uxtheme)

add_executable(fuicheck tools/fuicheck.cpp)
target_link_libraries(fuicheck PRIVATE fuicore)

add_executable(Setup WIN32 tools/setup/Setup.cpp tools/setup/Setup.rc tools/setup/Setup.manifest)
target_include_directories(Setup PRIVATE tools/setup res $<TARGET_FILE_DIR:LCEUIEditor>)
target_link_libraries(Setup PRIVATE comctl32 gdiplus ole32 shell32 shlwapi uuid)
set_source_files_properties(tools/setup/Setup.rc PROPERTIES OBJECT_DEPENDS $<TARGET_FILE:LCEUIEditor>)
add_dependencies(Setup LCEUIEditor)

add_executable(fmtcheck tools/fmtcheck.cpp)
target_link_libraries(fmtcheck PRIVATE fuicore)
