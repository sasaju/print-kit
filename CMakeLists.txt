cmake_minimum_required(VERSION 3.10)
project(print_kit VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt5 5.11.3 REQUIRED COMPONENTS Widgets Concurrent)

if(UNIX)
    find_package(Cups REQUIRED)
    set(PRINT_KIT_HAS_CUPS ON)
else()
    find_package(Cups QUIET)
    if(CUPS_FOUND)
        set(PRINT_KIT_HAS_CUPS ON)
    else()
        set(PRINT_KIT_HAS_CUPS OFF)
    endif()
endif()

add_executable(print-kit WIN32
    src/main.cpp
    src/window.cpp
    src/batch.cpp
    src/converter.cpp
    src/cupsmanager.cpp
    src/resources.qrc
)
target_link_libraries(print-kit PRIVATE Qt5::Widgets Qt5::Concurrent)
if(PRINT_KIT_HAS_CUPS)
    target_compile_definitions(print-kit PRIVATE PRINT_KIT_USE_CUPS)
    target_include_directories(print-kit PRIVATE ${CUPS_INCLUDE_DIRS} ${CUPS_INCLUDE_DIR})
    target_link_libraries(print-kit PRIVATE ${CUPS_LIBRARIES})
endif()
if(MSVC)
    target_compile_options(print-kit PRIVATE /utf-8)
elseif(MINGW)
    target_compile_options(print-kit PRIVATE -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
install(TARGETS print-kit RUNTIME DESTINATION bin)

set(WPS_SDK_ROOT "" CACHE PATH "WPS RPC SDK root containing include/wps/wpsapi.h")
if(WPS_SDK_ROOT AND UNIX)
    add_executable(print-kit-wps src/wpshelper.cpp src/wps_word.cpp src/wps_excel.cpp src/wps_ppt.cpp)
    target_include_directories(print-kit-wps PRIVATE
        ${WPS_SDK_ROOT}/include
        ${WPS_SDK_ROOT}/include/common
        ${WPS_SDK_ROOT}/include/wps
        ${WPS_SDK_ROOT}/include/et
        ${WPS_SDK_ROOT}/include/wpp)
    target_link_libraries(print-kit-wps PRIVATE Qt5::Widgets)
    install(TARGETS print-kit-wps RUNTIME DESTINATION bin)
endif()
