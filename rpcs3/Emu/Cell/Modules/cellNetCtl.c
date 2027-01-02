/* cellNetCtl: what the console knows of its network, the dialog that
 * connects it, and cellGameUpdate, which looks for a newer version of the
 * game and never finds one. C89. */

#include <stdio.h>
#include <string.h>

#include <retro_atomic.h>

#include "../hle_module.h"

#define NET_CTL_ERROR_NOT_INITIALIZED 0x80130101u
#define NET_CTL_ERROR_NOT_TERMINATED  0x80130102u
#define NET_CTL_ERROR_INVALID_ID      0x80130105u
#define NET_CTL_ERROR_INVALID_ADDR    0x80130107u
#define NET_CTL_ERROR_NOT_CONNECTED   0x80130108u
#define NET_CTL_ERROR_INVALID_TYPE    0x8013010au
#define NET_CTL_ERROR_INVALID_SIZE    0x8013010bu
#define NET_CTL_ERROR_DIALOG_CANCELED 0x80130190u

#define NET_CTL_STATE_DISCONNECTED 0
#define NET_CTL_STATE_IP_OBTAINED  3

/* What cellNetCtlGetInfo can be asked for */
enum
{
   NET_INFO_DEVICE = 1,
   NET_INFO_ETHER_ADDR,
   NET_INFO_MTU,
   NET_INFO_LINK,
   NET_INFO_LINK_TYPE,
   NET_INFO_BSSID,
   NET_INFO_SSID,
   NET_INFO_WLAN_SECURITY,
   NET_INFO_8021X_TYPE,
   NET_INFO_8021X_AUTH_NAME,
   NET_INFO_RSSI,
   NET_INFO_CHANNEL,
   NET_INFO_IP_CONFIG,
   NET_INFO_DHCP_HOSTNAME,
   NET_INFO_PPPOE_AUTH_NAME,
   NET_INFO_IP_ADDRESS,
   NET_INFO_NETMASK,
   NET_INFO_DEFAULT_ROUTE,
   NET_INFO_PRIMARY_DNS,
   NET_INFO_SECONDARY_DNS,
   NET_INFO_HTTP_PROXY_CONFIG,
   NET_INFO_HTTP_PROXY_SERVER,
   NET_INFO_HTTP_PROXY_PORT,
   NET_INFO_UPNP_CONFIG
};

#define NET_HOSTNAME_ROOM 256u
#define NET_ADDRESS_ROOM  16u

#define NET_UPNP_VALID 2 /* SCE_NP_SIGNALING_NETINFO_UPNP_STATUS_VALID */

#define NET_SYSUTIL_NETSTART_UNLOADED 0x0803u

static const char *const net_info_names[] =
{
   "???", "INFO_DEVICE", "INFO_ETHER_ADDR", "INFO_MTU", "INFO_LINK", "INFO_LINK_TYPE", "INFO_BSSID", "INFO_SSID",
   "INFO_WLAN_SECURITY", "INFO_8021X_TYPE", "INFO_8021X_AUTH_NAME", "INFO_RSSI", "INFO_CHANNEL", "INFO_IP_CONFIG",
   "INFO_DHCP_HOSTNAME", "INFO_PPPOE_AUTH_NAME", "INFO_IP_ADDRESS", "INFO_NETMASK", "INFO_DEFAULT_ROUTE",
   "INFO_PRIMARY_DNS", "INFO_SECONDARY_DNS", "INFO_HTTP_PROXY_CONFIG", "INFO_HTTP_PROXY_SERVER",
   "INFO_HTTP_PROXY_PORT", "INFO_UPNP_CONFIG"
};

static const char *net_info_name(uint32_t code)
{
   return net_info_names[code <= NET_INFO_UPNP_CONFIG ? code : 0];
}

/* The ones a game asks for every frame, which are in the log once: a bit
 * for each that has been, which the first call for it sets */
#define NET_INFO_LOGGED_ONCE ((1u << NET_INFO_ETHER_ADDR) | (1u << NET_INFO_DEVICE) | (1u << NET_INFO_MTU) | (1u << NET_INFO_LINK_TYPE) \
   | (1u << NET_INFO_IP_CONFIG) | (1u << NET_INFO_IP_ADDRESS) | (1u << NET_INFO_NETMASK) | (1u << NET_INFO_DEFAULT_ROUTE) \
   | (1u << NET_INFO_HTTP_PROXY_CONFIG) | (1u << NET_INFO_UPNP_CONFIG))

static retro_atomic_int_t s_net_info_logged;

static void net_ctl_reset(void)
{
   retro_atomic_store_release_int(&s_net_info_logged, 0);
}

static uint64_t cellNetCtlInit(const struct hle_caller *call)
{
   (void)call;
   if (hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_TERMINATED);
   hle_netctl_start(1);
   return 0;
}

static uint64_t cellNetCtlTerm(const struct hle_caller *call)
{
   (void)call;
   hle_netctl_start(0);
   return 0;
}

static uint64_t cellNetCtlGetState(const struct hle_caller *call)
{
   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   if (!HLE_ARG32(call, 0))
      return HLE_RESULT(NET_CTL_ERROR_INVALID_ADDR);
   hle_store32(call, HLE_ARG32(call, 0), (uint32_t)hle_net_state());
   return 0;
}

/* A handler, its argument, where its id goes: none is kept */
static uint64_t cellNetCtlAddHandler(const struct hle_caller *call)
{
   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   return HLE_ARG32(call, 2) ? 0 : HLE_RESULT(NET_CTL_ERROR_INVALID_ADDR);
}

static uint64_t cellNetCtlDelHandler(const struct hle_caller *call)
{
   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   return (int32_t)HLE_ARG32(call, 0) > 3 ? HLE_RESULT(NET_CTL_ERROR_INVALID_ID) : 0;
}

/* A text of the emulator's where the game wants it, the rest of the room
 * for it zeroed */
static void net_info_text(uint8_t *to, uint32_t room, enum hle_net_text_of which)
{
   memset(to, 0, room);
   hle_net_text(which, (char*)to, room);
}

static void net_info_put(uint8_t *to, uint32_t room, const char *text)
{
   memset(to, 0, room);
   strcpy((char*)to, text);
}

/* Which, and where it goes: a number, a text or the adapter's address */
static uint64_t cellNetCtlGetInfo(const struct hle_caller *call)
{
   const uint32_t code = HLE_ARG32(call, 0);
   const uint32_t info = HLE_ARG32(call, 1);
   uint8_t *to         = call->hle_memory + info;
   char said[96];

   if (!(info && code < 32 && ((NET_INFO_LOGGED_ONCE >> code) & 1)
         && ((unsigned)retro_atomic_fetch_or_int(&s_net_info_logged, (int)(1u << code)) >> code) & 1))
   {
      sprintf(said, "cellNetCtlGetInfo(code=0x%x (%s), info=*0x%x)", (unsigned)code, net_info_name(code), (unsigned)info);
      hle_log_warning(said);
   }

   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   if (!info)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_ADDR);
   if (code == NET_INFO_ETHER_ADDR)
   {
      hle_net_ether(to);
      return 0;
   }
   if (hle_net_state() == NET_CTL_STATE_DISCONNECTED)
      return HLE_RESULT(NET_CTL_ERROR_NOT_CONNECTED);

   switch (code)
   {
      case NET_INFO_DEVICE:            hle_store32(call, info, 0); break; /* wired */
      case NET_INFO_MTU:               hle_store32(call, info, 1500); break;
      case NET_INFO_LINK:              hle_store32(call, info, 1); break; /* connected */
      case NET_INFO_LINK_TYPE:         hle_store32(call, info, 4); break; /* 100BASE, full duplex */
      case NET_INFO_RSSI:              to[0] = 100; break;                /* wireless: how strong, of 100 */
      case NET_INFO_CHANNEL:           to[0] = 1; break;
      case NET_INFO_IP_CONFIG:         hle_store32(call, info, 1); break; /* a fixed address */
      case NET_INFO_DHCP_HOSTNAME:     net_info_text(to, NET_HOSTNAME_ROOM, HLE_NET_HOSTNAME); break;
      case NET_INFO_IP_ADDRESS:        net_info_text(to, NET_ADDRESS_ROOM, HLE_NET_ADDRESS); break;
      case NET_INFO_NETMASK:           net_info_put(to, NET_ADDRESS_ROOM, "255.255.255.0"); break;
      case NET_INFO_DEFAULT_ROUTE:     net_info_put(to, NET_ADDRESS_ROOM, "192.168.1.1"); break;
      case NET_INFO_PRIMARY_DNS:
      case NET_INFO_SECONDARY_DNS:     net_info_text(to, NET_ADDRESS_ROOM, HLE_NET_DNS); break;
      case NET_INFO_HTTP_PROXY_CONFIG: hle_store32(call, info, 0); break;
      case NET_INFO_UPNP_CONFIG:       hle_store32(call, info, hle_net_upnp() == NET_UPNP_VALID ? 0 : 1); break; /* on, off */
      default:
         sprintf(said, "cellNetCtlGetInfo: unsupported request: %s", net_info_name(code));
         hle_log_error(said);
   }
   return 0;
}

/* ---- the dialog that connects ---- */

static uint64_t cellNetCtlNetStartDialogLoadAsync(const struct hle_caller *call)
{
   const uint32_t param = HLE_ARG32(call, 0);
   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   if (!param)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_ADDR);
   if ((int32_t)hle_load32(call, param + 4) >= 2) /* for the network, for the PlayStation Network */
      return HLE_RESULT(NET_CTL_ERROR_INVALID_TYPE);
   if (hle_load32(call, param) != 12)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_SIZE);
   hle_net_start_dialog();
   return 0;
}

static uint64_t cellNetCtlNetStartDialogAbortAsync(const struct hle_caller *call)
{
   (void)call;
   return hle_netctl_started() ? 0 : HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
}

static uint64_t cellNetCtlNetStartDialogUnloadAsync(const struct hle_caller *call)
{
   const uint32_t result = HLE_ARG32(call, 0);
   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   if (!result)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_ADDR);
   if (hle_load32(call, result) != 8)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_SIZE);
   hle_store32(call, result + 4, hle_net_state() == NET_CTL_STATE_IP_OBTAINED ? 0 : NET_CTL_ERROR_DIALOG_CANCELED);
   hle_sysutil_event(NET_SYSUTIL_NETSTART_UNLOADED, 0);
   return 0;
}

static uint64_t cellNetCtlGetNatInfo(const struct hle_caller *call)
{
   const uint32_t info = HLE_ARG32(call, 0);
   uint32_t size;
   if (!hle_netctl_started())
      return HLE_RESULT(NET_CTL_ERROR_NOT_INITIALIZED);
   if (!info)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_ADDR);
   size = hle_load32(call, info);
   if (size != 16 && size != 20)
      return HLE_RESULT(NET_CTL_ERROR_INVALID_SIZE);
   hle_store32(call, info + 4, (uint32_t)hle_net_upnp());
   hle_store32(call, info + 8, 2);  /* STUN is fine */
   hle_store32(call, info + 12, 2); /* NAT type 2 */
   return 0;
}

/* ---- cellGameUpdate ---- */

#define GAME_UPDATE_NO_UPDATE 0u
#define GAME_UPDATE_FINISHED  5u
#define GAME_UPDATE_RESULT_SIZE 16u /* status, error, a version's text */

/* The game's function, what it is told, its own argument */
static int32_t game_update_tell(struct ppu_thread *thread, const uint64_t *args)
{
   uint64_t to[3];
   to[0] = args[1];
   to[1] = 0;
   to[2] = args[2];
   hle_guest_call(thread, (uint32_t)args[0], to, 3);
   return 0;
}

/* The same, told in a structure on the stack */
static int32_t game_update_tell_ex(struct ppu_thread *thread, const uint64_t *args)
{
   uint32_t taken;
   const uint32_t result = hle_stack_push(GAME_UPDATE_RESULT_SIZE, 4, &taken);
   uint64_t to[2];

   hle_guest_memory()[result + 3] = (uint8_t)args[1]; /* the status; the rest is 0 */
   to[0] = result;
   to[1] = args[2];
   hle_guest_call(thread, (uint32_t)args[0], to, 2);
   hle_stack_pop(result, taken);
   return 0;
}

/* (a parameter,) the game's function, its argument: the line says whether
 * there is a parameter first, and whether this is the end of a check */
static void game_update_later(const struct hle_caller *call, hle_callback_t tell)
{
   const unsigned kind = HLE_SIZE_OF(call->hle_line->hle_data);
   const unsigned at   = kind == 2;
   uint64_t args[3];
   args[0] = HLE_ARG32(call, at);
   args[1] = kind == 1 ? GAME_UPDATE_FINISHED : GAME_UPDATE_NO_UPDATE;
   args[2] = HLE_ARG32(call, at + 1);
   hle_sysutil_callback(tell, args, 3);
}

static uint64_t game_update_check(const struct hle_caller *call)
{
   game_update_later(call, game_update_tell);
   return 0;
}

static uint64_t game_update_check_ex(const struct hle_caller *call)
{
   game_update_later(call, game_update_tell_ex);
   return 0;
}

static const struct hle_function_info cellNetCtl_functions[] =
{
   HLE_FUNC(cellNetCtlInit, "", HLE_LOG_WARNING),
   HLE_FUNC_VOID(cellNetCtlTerm, "", HLE_LOG_WARNING),
   HLE_FUNC(cellNetCtlGetState, "state=*0x%1x", HLE_LOG_TRACE),
   HLE_FUNC(cellNetCtlAddHandler, "handler=*0x%1x, arg=*0x%2x, hid=*0x%3x", HLE_LOG_TODO),
   HLE_FUNC(cellNetCtlDelHandler, "hid=0x%1x", HLE_LOG_TODO),
   HLE_FUNC(cellNetCtlGetInfo, "code=0x%1x, info=*0x%2x", HLE_LOG_TRACE),
   HLE_FUNC(cellNetCtlNetStartDialogLoadAsync, "param=*0x%1x", HLE_LOG_WARNING),
   HLE_FUNC(cellNetCtlNetStartDialogAbortAsync, "", HLE_LOG_ERROR),
   HLE_FUNC(cellNetCtlNetStartDialogUnloadAsync, "result=*0x%1x", HLE_LOG_WARNING),
   HLE_FUNC(cellNetCtlGetNatInfo, "natInfo=*0x%1x", HLE_LOG_WARNING),
   HLE_TODO(cellNetCtlAddHandlerGameInt, ""),
   HLE_TODO(cellNetCtlConnectGameInt, ""),
   HLE_TODO(cellNetCtlDelHandlerGameInt, ""),
   HLE_TODO(cellNetCtlDisconnectGameInt, ""),
   HLE_TODO(cellNetCtlGetInfoGameInt, ""),
   HLE_TODO(cellNetCtlGetScanInfoGameInt, ""),
   HLE_TODO(cellNetCtlGetStateGameInt, ""),
   HLE_TODO(cellNetCtlScanGameInt, ""),
   HLE_TODO(cellGameUpdateInit, ""),
   HLE_TODO(cellGameUpdateTerm, ""),
   HLE_CHECKED(cellGameUpdateCheckStartAsync, "param=*0x%1x, cb_func=*0x%2x, userdata=*0x%3x", game_update_check, HLE_LOG_TODO, HLE_SIZED(2)),
   HLE_CHECKED(cellGameUpdateCheckFinishAsync, "cb_func=*0x%1x, userdata=*0x%2x", game_update_check, HLE_LOG_TODO, HLE_SIZED(1)),
   HLE_CHECKED(cellGameUpdateCheckStartWithoutDialogAsync, "cb_func=*0x%1x, userdata=*0x%2x", game_update_check, HLE_LOG_TODO, 0),
   HLE_TODO(cellGameUpdateCheckAbort, ""),
   HLE_CHECKED(cellGameUpdateCheckStartAsyncEx, "param=*0x%1x, cb_func=*0x%2x, userdata=*0x%3x", game_update_check_ex, HLE_LOG_TODO, HLE_SIZED(2)),
   HLE_CHECKED(cellGameUpdateCheckFinishAsyncEx, "cb_func=*0x%1x, userdata=*0x%2x", game_update_check_ex, HLE_LOG_TODO, HLE_SIZED(1)),
   HLE_CHECKED(cellGameUpdateCheckStartWithoutDialogAsyncEx, "cb_func=*0x%1x, userdata=*0x%2x", game_update_check_ex, HLE_LOG_TODO, 0)
};

HLE_MODULE_STATE(cellNetCtl, cellNetCtl_functions, net_ctl_reset);
