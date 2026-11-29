# Библиотека собирается и для платы (в составе прошивки), и для компьютера
# (вместе с хост-тестами из 421-bme/host-tests). Ни Pico SDK, ни платформы.
add_library(bme280_driver STATIC bme280-driver.c)
target_include_directories(bme280_driver PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
