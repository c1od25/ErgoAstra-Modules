# SPDX-License-Identifier: MIT
if(CONFIG_ERGOASTRA_UPDATE)
  string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef build_id)
  target_sources(app PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/update.c)
  if(CONFIG_SETTINGS)
    target_sources(app PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/first_boot.c)
  endif()
  set_source_files_properties(src/update.c src/first_boot.c TARGET_DIRECTORY app
    PROPERTIES COMPILE_DEFINITIONS "EA_BUILD_ID=\"${build_id}\"")
  target_include_directories(app PRIVATE ${CMAKE_CURRENT_LIST_DIR}/include)
endif()
