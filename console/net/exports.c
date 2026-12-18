// What mcpnet.irx gives, as ps2ip.irx gives it: the same name, version and numbers
// (PS2SDK's ps2ip.h has them), with the functions ps2mcp.irx uses and nothing at the rest.

#include <irx.h>

extern int _start(), lwip_accept(), lwip_bind(), lwip_close(), lwip_listen(), lwip_recv(), lwip_send(), lwip_socket(),
    lwip_setsockopt(), ps2ip_setconfig(), ps2ip_getconfig(), net_has_not();
extern unsigned ipaddr_addr();

DECLARE_EXPORT_TABLE(ps2ip, 2, 6)
DECLARE_EXPORT(_start)
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(lwip_accept)     // 4
DECLARE_EXPORT(lwip_bind)
DECLARE_EXPORT(lwip_close)
DECLARE_EXPORT(net_has_not)     // 7, lwip_connect
DECLARE_EXPORT(lwip_listen)
DECLARE_EXPORT(lwip_recv)
DECLARE_EXPORT(net_has_not)     // 10, lwip_recvfrom
DECLARE_EXPORT(lwip_send)
DECLARE_EXPORT(net_has_not)     // 12, lwip_sendto
DECLARE_EXPORT(lwip_socket)
DECLARE_EXPORT(net_has_not)     // 14 to 18: lwip_select, ioctl, getpeername, getsockname, getsockopt
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(net_has_not)
DECLARE_EXPORT(lwip_setsockopt) // 19
DECLARE_EXPORT(ps2ip_setconfig)
DECLARE_EXPORT(ps2ip_getconfig)
DECLARE_EXPORT(net_has_not)     // 22, ps2ip_input
DECLARE_EXPORT(net_has_not)     // 23, etharp_output
DECLARE_EXPORT(ipaddr_addr)     // 24, which ps2ip.h calls inet_addr
END_EXPORT_TABLE
