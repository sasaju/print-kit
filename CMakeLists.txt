cmake_minimum_required(VERSION 3.10)

set(PRINT_KIT_VERSION_OVERRIDE "" CACHE STRING "Override package version (defaults to VERSION file)")
if(PRINT_KIT_VERSION_OVERRIDE)
    set(PRINT_KIT_VERSION "${PRINT_KIT_VERSION_OVERRIDE}")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PRINT_KIT_VERSION_RAW)
    string(STRIP "${PRINT_KIT_VERSION_RAW}" PRINT_KIT_VERSION)
else()
    set(PRINT_KIT_VERSION "0.1.0")
endif()

project(print_kit VERSION ${PRINT_KIT_VERSION} LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt5 5.11.3 REQUIRED COMPONENTS Widgets Concurrent Network)
if(UNIX AND NOT APPLE)
    find_package(Qt5 5.11.3 QUIET COMPONENTS DBus)
endif()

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
    src/core/dispatch.cpp
    src/core/dispatch.h
    src/ui/task.h
    src/core/batch.cpp
    src/core/converter.h
    src/core/converter.cpp
    src/core/cupsmanager.cpp
    src/core/history.h
    src/core/history.cpp
    src/core/printerprefs.h
    src/core/printerprefs.cpp
    src/core/processmonitor.h
    src/core/processmonitor.cpp
    src/core/singleinstance.h
    src/core/singleinstance.cpp
)

set(UI_SOURCES
    src/ui/widgets.h
    src/ui/historypage.h
    src/ui/historypage.cpp
    src/ui/processmonitordialog.h
    src/ui/processmonitordialog.cpp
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
target_compile_definitions(print-kit PRIVATE PRINT_KIT_VERSION="${PROJECT_VERSION}")
target_link_libraries(print-kit PRIVATE Qt5::Widgets Qt5::Concurrent Qt5::Network)
if(TARGET Qt5::DBus)
    target_compile_definitions(print-kit PRIVATE PRINT_KIT_USE_DBUS_NOTIFY)
    target_link_libraries(print-kit PRIVATE Qt5::DBus)
endif()
if(WIN32)
    target_link_libraries(print-kit PRIVATE psapi)
endif()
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

option(PRINT_KIT_TESTS "Build tests (requires Poppler CLI tools)" OFF)
if(PRINT_KIT_TESTS)
    enable_testing()
    add_executable(print-kit-tests tests/core_tests.cpp src/core/dispatch.cpp
        src/core/history.cpp src/core/singleinstance.cpp src/core/converter.cpp
        src/core/batch.cpp src/core/cupsmanager.cpp)
    target_include_directories(print-kit-tests PRIVATE src)
    target_link_libraries(print-kit-tests PRIVATE Qt5::Widgets Qt5::Network)
    add_test(NAME print-kit-core COMMAND print-kit-tests)
    set_tests_properties(print-kit-core PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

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
    target_include_directories(print-kit-wps PRIVATE src/wps)
    target_include_directories(print-kit-wps SYSTEM PRIVATE
        ${WPS_SDK_ROOT}/include
        ${WPS_SDK_ROOT}/include/common
        ${WPS_SDK_ROOT}/include/wps
        ${WPS_SDK_ROOT}/include/et
        ${WPS_SDK_ROOT}/include/wpp)
    target_link_libraries(print-kit-wps PRIVATE Qt5::Widgets)
    install(TARGETS print-kit-wps RUNTIME DESTINATION bin)
endif()
