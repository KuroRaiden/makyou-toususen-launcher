cmake_minimum_required(VERSION 3.24)
project(MakyouLink LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(MAKYOU_SDL "" CACHE PATH "SDL3 Visual C++ SDK root")
set(MAKYOU_IMGUI "" CACHE PATH "Dear ImGui source root")
set(MAKYOU_GEKKO "" CACHE PATH "GekkoNet source root")
set(MAKYOU_GENESIS "" CACHE PATH "Genesis Plus GX source root, for libretro.h")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(NO_ASIO_BUILD ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
find_package(SDL3 CONFIG REQUIRED PATHS "${MAKYOU_SDL}/cmake" NO_DEFAULT_PATH)
add_subdirectory("${MAKYOU_GEKKO}/GekkoLib" gekko)
set_property(TARGET GekkoNet PROPERTY MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")

add_library(makyou_game STATIC core.cpp net.cpp)
target_include_directories(makyou_game PUBLIC "${MAKYOU_GENESIS}/libretro/libretro-common/include")
target_link_libraries(makyou_game PUBLIC SDL3::SDL3 GekkoNet bcrypt ws2_32)
target_compile_definitions(makyou_game PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)

add_library(MakyouUi STATIC
    "${MAKYOU_IMGUI}/imgui.cpp" "${MAKYOU_IMGUI}/imgui_draw.cpp"
    "${MAKYOU_IMGUI}/imgui_tables.cpp" "${MAKYOU_IMGUI}/imgui_widgets.cpp"
    "${MAKYOU_IMGUI}/backends/imgui_impl_sdl3.cpp"
    "${MAKYOU_IMGUI}/backends/imgui_impl_sdlrenderer3.cpp")
target_include_directories(MakyouUi PUBLIC "${MAKYOU_IMGUI}")
target_link_libraries(MakyouUi PUBLIC makyou_game)
target_compile_options(MakyouUi PRIVATE /utf-8)
add_executable(MakyouLink WIN32 main.cpp)
target_link_libraries(MakyouLink PRIVATE MakyouUi)
set_target_properties(MakyouLink PROPERTIES OUTPUT_NAME "Makyou Toususen launcher")

add_executable(MakyouRelay relay.cpp)
target_link_libraries(MakyouRelay PRIVATE makyou_game)
set_target_properties(MakyouRelay PROPERTIES OUTPUT_NAME "Makyou Relay")

add_executable(MakyouVerify EXCLUDE_FROM_ALL verify.cpp)
target_link_libraries(MakyouVerify PRIVATE makyou_game)

add_executable(MakyouUiVerify EXCLUDE_FROM_ALL main.cpp)
target_compile_definitions(MakyouUiVerify PRIVATE MAKYOU_UI_TEST)
target_link_libraries(MakyouUiVerify PRIVATE MakyouUi)

foreach(target IN ITEMS MakyouLink MakyouRelay MakyouVerify MakyouUiVerify makyou_game)
    target_compile_options(${target} PRIVATE /utf-8 /W4)
endforeach()
