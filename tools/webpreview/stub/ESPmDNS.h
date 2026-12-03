#pragma once
class MDNSClass { public: bool begin(const char *) { return true; } void end() {} void addService(const char *, const char *, int) {} };
static MDNSClass MDNS;
/* mdns.h and esp_netif.h, as far as web.cpp uses them */
typedef struct esp_netif_obj esp_netif_t;
enum { MDNS_EVENT_ANNOUNCE_IP4 = 1 << 3 };
inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *) { return nullptr; }
inline int mdns_netif_action(esp_netif_t *, int) { return 0; }
