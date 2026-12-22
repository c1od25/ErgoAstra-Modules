zephyr_include_directories(include)
if(CONFIG_ZMK_SPLIT_BLE_AUX_CONTROL)
  target_sources(app PRIVATE src/aux_control.c)
endif()
