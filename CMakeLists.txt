cmake_minimum_required(VERSION 3.10)
project(print_kit VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt5 5.11.3 REQUIRED COMPONENTS Widgets Concurrent Network)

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

set(CORE_SOURCES
    src/core/model.h
    src/core/batch.cpp
    src/core/converter.h
    src/core/converter.cpp
    src/core/cupsmanager.cpp
    src/core/singleinstance.h
    src/core/singleinstance.cpp
)

set(UI_SOURCES
    src/ui/widgets.h
    src/ui/quickprintdialog.h
    src/ui/quickprintdialog.cpp
    src/ui/settingspage.h
    src/ui/settingspage.cpp
    src/ui/aboutpage.h
    src/ui/aboutpage.cpp
    src/ui/window.h
    src/ui/window.cpp
)

set(RESOURCE_FILES
    resources/resources.qrc
)

add_executable(print-kit WIN32
    src/main.cpp
    ${CORE_SOURCES}
    ${UI_SOURCES}
    ${RESOURCE_FILES}
)
target_include_directories(print-kit PRIVATE src)
target_link_libraries(print-kit PRIVATE Qt5::Widgets Qt5::Concurrent Qt5::Network)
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
    set(WPS_SOURCES
        src/wps/wpshelper.h
        src/wps/wpshelper.cpp
        src/wps/wps_word.cpp
        src/wps/wps_excel.cpp
        src/wps/wps_ppt.cpp
    )
    add_executable(print-kit-wps ${WPS_SOURCES})
    target_include_directories(print-kit-wps PRIVATE
        src/wps
        ${WPS_SDK_ROOT}/include
        ${WPS_SDK_ROOT}/include/common
        ${WPS_SDK_ROOT}/include/wps
        ${WPS_SDK_ROOT}/include/et
        ${WPS_SDK_ROOT}/include/wpp)
    target_link_libraries(print-kit-wps PRIVATE Qt5::Widgets)
    install(TARGETS print-kit-wps RUNTIME DESTINATION bin)
endif()
