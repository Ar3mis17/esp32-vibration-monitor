#pragma once
#include "screen.h"

// Starts a WPA2 access point and the dashboard at http://192.168.4.1.
// The key is random per board and kept in NVS.
const net_info_t *web_start(void);
