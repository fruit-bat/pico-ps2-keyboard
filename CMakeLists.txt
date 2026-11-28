add_library(pico_ps2_keyboard INTERFACE)

pico_generate_pio_header(pico_ps2_keyboard ${CMAKE_CURRENT_LIST_DIR}/src/ps2kbd.pio)

target_sources(pico_ps2_keyboard INTERFACE
  ${CMAKE_CURRENT_LIST_DIR}/src/ps2kbd.c
)

target_include_directories(pico_ps2_keyboard INTERFACE
  ${CMAKE_CURRENT_LIST_DIR}/src
)

target_link_libraries(pico_ps2_keyboard INTERFACE
  hardware_pio
  hardware_clocks
  hardware_gpio
  pico_time
)
