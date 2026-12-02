cmake_minimum_required(VERSION 3.16)
project(inotify_tracker LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 핵심 기능 (inotify 감시 + 변경사항 추적 + 오피스 글자 + 하드웨어 측정 + 로그): Qt 없이도 빌드된다
find_package(Threads REQUIRED)
add_library(tracker_core STATIC
  src/Watcher.cpp src/Tracker.cpp src/LiveFeed.cpp src/OfficeText.cpp src/HardwareMonitor.cpp src/Log.cpp)
target_include_directories(tracker_core PUBLIC src)
# miniz (ZIP 풀기, 퍼블릭 도메인 / MIT): 오피스 문서 안의 XML을 꺼내는 데만 쓴다
target_include_directories(tracker_core PRIVATE third_party/miniz)
target_link_libraries(tracker_core PUBLIC Threads::Threads)
set_source_files_properties(src/OfficeText.cpp PROPERTIES COMPILE_OPTIONS "-w")  # miniz 경고는 우리 코드가 아님

add_executable(core_test tests/core_test.cpp)
target_link_libraries(core_test PRIVATE tracker_core)
enable_testing()
add_test(NAME core_test COMMAND core_test)

# GUI: Qt6가 있으면 Qt6, 없으면 Qt5
find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets)
if(QT_FOUND)
  set(CMAKE_AUTOMOC ON)
  find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
  # 화면 코드는 라이브러리로 묶어서 앱과 화면 테스트가 같이 쓴다
  add_library(tracker_gui STATIC src/MainWindow.cpp src/CharacterStage.cpp src/FileBrowser.cpp src/HardwarePanel.cpp)
  target_link_libraries(tracker_gui PUBLIC tracker_core Qt${QT_VERSION_MAJOR}::Widgets)
  add_executable(inotify_tracker src/main.cpp)
  target_link_libraries(inotify_tracker PRIVATE tracker_gui)

  # 화면 테스트 (Qt Test, 화면 없이 offscreen으로 실제 창을 띄워 눌러 본다)
  find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS Test)
  if(TARGET Qt${QT_VERSION_MAJOR}::Test)
    add_executable(gui_test tests/gui_test.cpp)
    target_link_libraries(gui_test PRIVATE tracker_gui Qt${QT_VERSION_MAJOR}::Test)
    add_test(NAME gui_test COMMAND gui_test)
    set_tests_properties(gui_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
else()
  message(WARNING "Qt를 못 찾아서 GUI는 빼고 core_test만 빌드합니다 (sudo apt install qt6-base-dev)")
endif()
