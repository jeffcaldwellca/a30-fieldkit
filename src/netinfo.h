#ifndef FK_NETINFO_H
#define FK_NETINFO_H
#include <stddef.h>
#include <stdint.h>

typedef struct { char iface[32]; uint32_t ip; int prefix; char gateway[48]; char ssid[96]; } netinfo;

int netinfo_read(const char *iface, netinfo *out);
int netinfo_parse_proc_route(const char *text, const char *iface, char *gw, size_t n);
int netinfo_parse_wpa_status(const char *text, char *ssid, size_t n);
int netinfo_parse_mac_route(const char *text, char *gw, size_t n);
void netinfo_cidr_str(const netinfo *ni, char *out, size_t n);
#endif
