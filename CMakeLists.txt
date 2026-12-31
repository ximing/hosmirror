cmake_minimum_required(VERSION 3.22)
project(HosMirror VERSION 0.2.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
  add_compile_options(/utf-8)
endif()
if(APPLE AND NOT DEFINED WrapOpenGL_AGL)
  # Qt 6.8.3's FindWrapOpenGL still adds -framework AGL even on SDKs without it.
  set(WrapOpenGL_AGL "$<0:AGL>")
endif()
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network WebSockets Gui Quick Widgets)
find_path(AV_INCLUDE libavcodec/avcodec.h REQUIRED)
add_library(engine src/wire.cpp src/video.cpp src/device.cpp src/companion.cpp src/record.cpp src/keys.cpp src/clip.cpp src/scroll.cpp)
target_include_directories(engine PUBLIC src PRIVATE ${AV_INCLUDE})
target_link_libraries(engine PUBLIC Qt6::Core Qt6::Network Qt6::WebSockets Qt6::Gui)
foreach(lib avcodec avutil swscale)
  find_library(${lib}_LIB NAMES ${lib} REQUIRED)
  target_link_libraries(engine PRIVATE ${${lib}_LIB})
endforeach()
add_executable(hosmirror src/main.cpp src/setup.h)
set_target_properties(hosmirror PROPERTIES AUTOMOC ON)
target_link_libraries(hosmirror PRIVATE engine Qt6::Quick Qt6::Widgets)
if(APPLE)
  enable_language(OBJCXX)
  set_target_properties(hosmirror PROPERTIES OBJCXX_STANDARD 20)
  set_source_files_properties(src/macvideo.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_sources(hosmirror PRIVATE src/macvideo.mm)
  target_link_libraries(engine PRIVATE "-framework CoreVideo")
  target_link_libraries(hosmirror PRIVATE "-framework AppKit" "-framework AVFoundation"
    "-framework CoreMedia" "-framework CoreImage" "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics")
  set(icon "${CMAKE_CURRENT_BINARY_DIR}/HosMirror.icns")
  add_custom_command(OUTPUT "${icon}"
    COMMAND /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/icon-macos.sh"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/HosMirror.png" "${icon}"
    DEPENDS assets/HosMirror.png scripts/icon-macos.sh VERBATIM)
  set_source_files_properties("${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(hosmirror PRIVATE "${icon}")
  set_target_properties(hosmirror PROPERTIES
    OUTPUT_NAME HosMirror
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME HosMirror
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ximing.HosMirror
    MACOSX_BUNDLE_ICON_FILE HosMirror.icns
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
    INSTALL_RPATH "@executable_path/../Frameworks")
  target_compile_definitions(hosmirror PRIVATE HOSMIRROR_VERSION="${PROJECT_VERSION}")
endif()
qt_add_resources(hosmirror ui PREFIX "/" FILES src/Main.qml assets/HosMirror.png)
include(CTest)
if(BUILD_TESTING)
  add_executable(engine_tests tests/tests.cpp)
  target_link_libraries(engine_tests PRIVATE engine)
  add_test(NAME engine COMMAND engine_tests)
  set_tests_properties(engine PROPERTIES ENVIRONMENT "HOSMIRROR_SOFTWARE=1;HOSMIRROR_CONFIG=${CMAKE_BINARY_DIR}/engine-config.ini")
  add_test(NAME window COMMAND hosmirror --smoke)
  set_tests_properties(window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;HOSMIRROR_CONFIG=${CMAKE_BINARY_DIR}/smoke-config.ini")
  set_tests_properties(engine window PROPERTIES TIMEOUT 15)
endif()
