# Application transport is linked by the wireless module.
target_sources_ifdef(CONFIG_LAB_RF24_NATIVE_ESB app PRIVATE esb_backend.c)
