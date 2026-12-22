#pragma once
#define OUT_RF24 4
#define OUT_ESB OUT_RF24

/* Preserve the original output command in the low bits. */
#define OUT_BOTH_FLAG 0x80
#define OUT_BOTH_TOG (OUT_BOTH_FLAG | OUT_TOG)
#define OUT_BOTH_USB (OUT_BOTH_FLAG | OUT_USB)
#define OUT_BOTH_BLE (OUT_BOTH_FLAG | OUT_BLE)
#define OUT_BOTH_RF24 (OUT_BOTH_FLAG | OUT_RF24)
#define OUT_BOTH_ESB OUT_BOTH_RF24

#define BT_CLR_ALL_HOLD_CMD 6
#define BT_CLR_ALL_HOLD BT_CLR_ALL_HOLD_CMD 0
