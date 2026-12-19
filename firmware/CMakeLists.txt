# ESP-IDF project: automated plant watering controller.
cmake_minimum_required(VERSION 3.16)

# Version reported in the app descriptor, the JSON API and OTA checks.
set(PROJECT_VER "1.0.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(plant_watering)
