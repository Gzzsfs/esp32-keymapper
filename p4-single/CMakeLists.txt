# P4 單板：一塊 ESP32-P4 取代 S3-A＋S3-B。高速 USB 口（板上 HUSB）當主機讀鍵鼠，全速口（FUSB）當觸控屏接手機。
# P4 一律用 v5.5.7（D:\esp\v5.5.7\esp-idf）。v1.x 晶片用獨立構建目錄 build-p4v1＋sdkconfig.rev1.defaults；v3.x 才是預設 sdkconfig.defaults。主項目的 5.5.1 編不了。
# 程式直接沿用 touch-side/main（映射、手機 USB、APP 通訊）和 input-side/components/kminput（讀鍵鼠）。
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "../common" "../input-side/components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(p4_single)

# 一般版才用 IDF 的外接 Hub。只改建置目錄裡的副本，含 HCD 的低速中斷輪詢排程。保留全速鎖定和 8K 的 TinyUSB 主機。
if(NOT KM_8K)
    idf_component_get_property(usb_lib usb COMPONENT_LIB)
    idf_component_get_property(usb_dir usb COMPONENT_DIR)
    idf_component_get_property(input_lib kminput COMPONENT_LIB)
    set(hub_dir "${CMAKE_CURRENT_SOURCE_DIR}/hub")
    set(local_usb "${CMAKE_BINARY_DIR}/km-usb")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${hub_dir}/p4-hub.patch")
    get_target_property(usb_sources ${usb_lib} SOURCES)
    foreach(source IN ITEMS enum.c ext_hub.c ext_port.c hcd_dwc.c)
        configure_file("${usb_dir}/${source}" "${local_usb}/${source}" COPYONLY)
        list(FILTER usb_sources EXCLUDE REGEX "(^|/)${source}$")
        list(APPEND usb_sources "${local_usb}/${source}")
    endforeach()
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --no-index "${hub_dir}/p4-hub.patch"
                    WORKING_DIRECTORY "${local_usb}" RESULT_VARIABLE patch_result)
    if(NOT patch_result EQUAL 0)
        message(FATAL_ERROR "P4 Hub 修補無法套用，請核對 ESP-IDF 5.5.7 的 USB 驅動版本")
    endif()
    set_property(TARGET ${usb_lib} PROPERTY SOURCES "${usb_sources}")
    target_include_directories(${usb_lib} PRIVATE "${hub_dir}")
    target_include_directories(${input_lib} PRIVATE "${hub_dir}")
    target_compile_definitions(${input_lib} PRIVATE KM_P4_HUB=1)
endif()