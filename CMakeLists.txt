# ESP32 Flight Tracker

cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(esp32-flight-tracker)

idf_component_get_property(wifi_bus tuanpmt__esp_bus COMPONENT_LIB)
idf_component_get_property(gpio_driver esp_driver_gpio COMPONENT_LIB)
idf_component_get_property(ledc_driver esp_driver_ledc COMPONENT_LIB)
target_link_libraries(${wifi_bus} PUBLIC ${gpio_driver} ${ledc_driver})
