zephyr_include_directories(include)
if(CONFIG_ZMK_STUDIO_BEHAVIORS)
  target_sources(app PRIVATE src/outputs.c src/behavior_outputs.c src/behavior_bt.c)
  if(NOT CONFIG_ZMK_STUDIO AND CONFIG_DT_HAS_ZMK_BEHAVIOR_STUDIO_UNLOCK_ENABLED)
    target_sources(app PRIVATE src/unlock_peer.c)
  endif()
  if(CONFIG_DT_HAS_LAB_BEHAVIOR_BLUETOOTH_ENABLED)
    target_sources(app PRIVATE src/host_controls.c)
  endif()
endif()

target_sources_ifdef(CONFIG_ZMK_STUDIO_TRANSPORT_CDC app PRIVATE src/cdc_rpc_transport.c)
target_sources_ifdef(CONFIG_ERGOASTRA_STUDIO_RESET app PRIVATE src/lab_settings_reset.c)

set(messages "${CMAKE_BINARY_DIR}/lab-studio-messages")
if(CONFIG_ERGOASTRA_STUDIO_RPC)
  # Extend a build-local copy; never edit the pinned upstream messages.
  file(MAKE_DIRECTORY "${messages}/proto/zmk")
  foreach(proto studio.proto meta.proto behaviors.proto keymap.proto
                studio.options.in behaviors.options.in keymap.options.in)
    configure_file("${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/${proto}"
                   "${messages}/proto/zmk/${proto}" COPYONLY)
  endforeach()
  configure_file(proto/core.proto "${messages}/proto/zmk/core.proto" COPYONLY)
  configure_file(proto/use-schema.cmake "${messages}/use-schema.cmake" COPYONLY)
  set(CMAKE_PROJECT_zmk_INCLUDE "${messages}/use-schema.cmake" CACHE INTERNAL
      "ErgoAstra Studio message schema")
  # Products can supply firmware_release.h directly or pass a version string.
  if(DEFINED EA_STUDIO_VERSION)
    file(WRITE "${messages}/firmware_release.h"
         "#define LAB_FIRMWARE_VERSION \"${EA_STUDIO_VERSION}\"\n#define LAB_FIRMWARE_RELEASE_DATE \"\"\n")
    target_include_directories(app PRIVATE "${messages}")
  endif()
  target_sources(app PRIVATE src/lab_firmware_info.c)
  if(CONFIG_ERGOASTRA_STUDIO_SYNC)
    target_sources(app PRIVATE src/lab_sync_status.c)
    target_sources_ifdef(CONFIG_LAB_RF24_WIRELESS_SETTINGS app PRIVATE src/lab_wireless_rpc.c)
  endif()
elseif(CMAKE_PROJECT_zmk_INCLUDE STREQUAL "${messages}/use-schema.cmake")
  unset(CMAKE_PROJECT_zmk_INCLUDE CACHE)
endif()
