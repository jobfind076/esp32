cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# 1. Додавання шляху до компонента esp_littlefs у PlatformIO
get_filename_component(configName "${CMAKE_BINARY_DIR}" NAME)
list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_SOURCE_DIR}/.pio/libdeps/${configName}/esp_littlefs")

project(4_littlefs)

# 2. Генерація образу LittleFS
# Припустимо, ви створили папку з назвою 'data' у корені проєкту та розмістили в ній файли
# 'storage' має відповідати імені розділу, визначеному в partitions.csv
# 'data' — це ім'я папки, в якій зберігаються ваші файли
# Must be placed AFTER project()
littlefs_create_partition_image(storage data FLASH_IN_PROJECT)
