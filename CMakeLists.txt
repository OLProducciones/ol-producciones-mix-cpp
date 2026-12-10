cmake_minimum_required(VERSION 3.20)
project(olmix LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(olmix WIN32
    src/main.cpp
    src/audio.cpp
    src/voice.cpp
    src/update.cpp
    src/compat.cpp
    src/packs.cpp
    src/samples.cpp
    src/fx.cpp
    src/biblioteca.cpp
    src/tono.cpp
)
target_link_libraries(olmix PRIVATE
    ole32 oleaut32 uuid mfplat mfreadwrite mf avrt comctl32 sapi propsys shell32 mfuuid wininet bcrypt
)
target_compile_definitions(olmix PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(olmix PRIVATE /W3 /utf-8)
endif()
