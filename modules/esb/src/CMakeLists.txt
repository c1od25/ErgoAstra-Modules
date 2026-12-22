# Application transport is linked by the wireless module.
target_sources_ifdef(CONFIG_LAB_RF24_NATIVE_ESB app PRIVATE rf24_native_esb.c)
