#pragma once
// Definitions from the installed NimBLE host and controller headers.
#define BLE_HS_EALREADY 2
#define BLE_HS_ENOMEM 6
#define BLE_HS_ENOTCONN 7
#define BLE_HS_ECONTROLLER 12
#define BLE_HS_ETIMEOUT 13
#define BLE_HS_EBUSY 15
#define BLE_HS_EREJECT 16
#define BLE_HS_ETIMEOUT_HCI 19
#define BLE_HS_ENOTSYNCED 22
#define BLE_HS_ERR_HCI_BASE 0x200
#define BLE_HS_HCI_ERR(x) ((x) ? BLE_HS_ERR_HCI_BASE + (x) : 0)
#define BLE_ERR_CONN_SPVN_TMO 0x08
#define BLE_ERR_CONN_REJ_RESOURCES 0x0d
#define BLE_ERR_CONN_REJ_SECURITY 0x0e
#define BLE_ERR_CONN_ACCEPT_TMO 0x10
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define BLE_ERR_CONN_TERM_LOCAL 0x16
#define BLE_ERR_CONN_ESTABLISHMENT 0x3e
