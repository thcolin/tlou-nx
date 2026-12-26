// SPDX-License-Identifier: GPL-2.0-or-later
// Console hors ligne : le réseau, la voix, le JPEG, le PNG et la vidéo H.264 répondent comme sans service.
#include "recomp_runtime.h"
#include <stdint.h>
#include <string.h>

#define REPONSE(v) do { ctx->rax = (uint64_t)(int64_t)(int32_t)(v); SHIM_RETURN(); } while (0)
#define SERVICE(nom, v) void shim_##nom(GuestContext *ctx) { REPONSE(v); }
static _Atomic int numero = 1;
#define NUMERO(nom) void shim_##nom(GuestContext *ctx) { REPONSE(numero++); }
#define EN_PANNE(nom) SERVICE(nom, 0x80410132) /* SCE_NET_ERROR_ENETDOWN */
#define SANS_HTTP(nom) SERVICE(nom, 0x80431068) /* SCE_HTTP_ERROR_TIMEOUT */

SERVICE(sceNetInit, 0) SERVICE(sceNetTerm, 0) SERVICE(sceNetPoolDestroy, 0) SERVICE(sceNetResolverDestroy, 0) SERVICE(sceNetEpollDestroy, 0)
SERVICE(sceNetEpollControl, 0) SERVICE(sceNetEpollWait, 0) SERVICE(sceNetSocketAbort, 0) SERVICE(sceNetSocketClose, 0)
NUMERO(sceNetPoolCreate) NUMERO(sceNetResolverCreate) NUMERO(sceNetEpollCreate)
EN_PANNE(sceNetSocket) EN_PANNE(sceNetConnect) EN_PANNE(sceNetBind) EN_PANNE(sceNetListen) EN_PANNE(sceNetRecv) EN_PANNE(sceNetRecvfrom)
EN_PANNE(sceNetSend) EN_PANNE(sceNetSendto) EN_PANNE(sceNetSetsockopt) EN_PANNE(sceNetGetsockopt) EN_PANNE(sceNetGetsockname) EN_PANNE(sceNetResolverStartNtoa)
void shim_sceNetErrnoLoc(GuestContext *ctx) { ctx->rax = ctx->fs_base + RECOMP_TCB_NET_ERRNO_SLOT; SHIM_RETURN(); }
#define ORDRE(nom, e) void shim_##nom(GuestContext *ctx) { ctx->rax = e; SHIM_RETURN(); }
ORDRE(sceNetHtonl, __builtin_bswap32((uint32_t)ctx->rdi)) ORDRE(sceNetNtohl, __builtin_bswap32((uint32_t)ctx->rdi))
ORDRE(sceNetHtons, __builtin_bswap16((uint16_t)ctx->rdi)) ORDRE(sceNetNtohs, __builtin_bswap16((uint16_t)ctx->rdi))
ORDRE(sceNetHtonll, __builtin_bswap64(ctx->rdi)) ORDRE(sceNetNtohll, __builtin_bswap64(ctx->rdi))
void shim_sceNetInetNtop(GuestContext *ctx) {
    if (ctx->rcx && ctx->rdx) ctx->mem_base[ctx->rdx] = 0;
    ctx->rax = ctx->rdx;
    SHIM_RETURN();
}
SERVICE(sceNetInetPton, 0) SERVICE(inet_pton, 0)
#define SANS_SOCKET(nom) void shim_##nom(GuestContext *ctx) { set_guest_errno(ctx, 50); ctx->rax = UINT64_MAX; SHIM_RETURN(); }
SANS_SOCKET(socket) SANS_SOCKET(connect) SANS_SOCKET(bind) SANS_SOCKET(listen) SANS_SOCKET(accept) SANS_SOCKET(recv) SANS_SOCKET(recvfrom)
SANS_SOCKET(send) SANS_SOCKET(sendto) SANS_SOCKET(setsockopt)

SERVICE(sceNetCtlInit, 0)
void shim_sceNetCtlGetState(GuestContext *ctx) { if (ctx->rdi) MEM_U32(ctx->rdi) = 0; REPONSE(0); }
SERVICE(sceNetCtlGetInfo, 0x80412108) SERVICE(sceNetCtlGetNatInfo, 0x80412108) /* SCE_NET_CTL_ERROR_NOT_CONNECTED */

NUMERO(sceHttpInit) NUMERO(sceHttpCreateTemplate) NUMERO(sceHttpCreateConnectionWithURL) NUMERO(sceHttpCreateRequestWithURL)
SERVICE(sceHttpTerm, 0) SERVICE(sceHttpDeleteTemplate, 0) SERVICE(sceHttpDeleteConnection, 0) SERVICE(sceHttpDeleteRequest, 0) SERVICE(sceHttpAddRequestHeader, 0)
SERVICE(sceHttpRemoveRequestHeader, 0) SERVICE(sceHttpSetNonblock, 0) SERVICE(sceHttpsSetSslCallback, 0) SERVICE(sceHttpSetEpoll, 0) SERVICE(sceHttpUnsetEpoll, 0)
SERVICE(sceHttpCreateEpoll, 0) SERVICE(sceHttpDestroyEpoll, 0) SERVICE(sceHttpWaitRequest, 0)
SANS_HTTP(sceHttpSendRequest) SANS_HTTP(sceHttpReadData) SANS_HTTP(sceHttpGetStatusCode) SANS_HTTP(sceHttpGetAllResponseHeaders)
SANS_HTTP(sceHttpGetResponseContentLength) SANS_HTTP(sceHttpParseResponseHeader) SANS_HTTP(sceHttpUriBuild) SANS_HTTP(sceHttpUriParse)

#define SANS_VOIX(nom) SERVICE(nom, 0x804e0002)
SERVICE(sceVoiceInit, 0) SERVICE(sceVoiceEnd, 0) SERVICE(sceVoiceStart, 0) SERVICE(sceVoiceStop, 0) SERVICE(sceVoiceDeletePort, 0) SERVICE(sceVoiceSetMuteFlag, 0)
SERVICE(sceVoiceSetVolume, 0) SERVICE(sceVoiceConnectIPortToOPort, 0) SERVICE(sceVoiceWriteToIPort, 0)
void shim_sceVoiceCreatePort(GuestContext *ctx) { if (ctx->rdi) MEM_U32(ctx->rdi) = (uint32_t)numero++; REPONSE(0); }
SANS_VOIX(sceVoiceGetPortInfo) SANS_VOIX(sceVoiceReadFromOPort) SANS_VOIX(sceVoiceGetMuteFlag)

#define SANS_CODEC(nom) SERVICE(nom, 0x80650001)
SANS_CODEC(sceJpegDecCreate) SANS_CODEC(sceJpegDecDecode) SANS_CODEC(sceJpegDecParseHeader) SERVICE(sceJpegDecDelete, 0) SERVICE(sceJpegDecQueryMemorySize, 0x10000)
SANS_CODEC(sceJpegEncCreate) SANS_CODEC(sceJpegEncEncode) SERVICE(sceJpegEncDelete, 0) SERVICE(sceJpegEncQueryMemorySize, 0x10000)
SANS_CODEC(scePngDecCreate) SANS_CODEC(scePngDecDecode) SANS_CODEC(scePngDecParseHeader) SERVICE(scePngDecDelete, 0) SERVICE(scePngDecQueryMemorySize, 0x10000)
SANS_CODEC(sceVideodecCreateDecoder) SANS_CODEC(sceVideodecDecode) SERVICE(sceVideodecDeleteDecoder, 0) SANS_CODEC(sceVideodecFlush)
SANS_CODEC(sceVideodecQueryResourceInfo) SERVICE(sceVideodecReset, 0)

// ce que les autres modules demandent au réseau de PS4Recomp : rien n'est connecté, tout vaut zéro
#define ABSENT(nom) uint64_t nom(void) { return 0; }
ABSENT(ps4_net_kernel_close) ABSENT(ps4_net_kernel_fcntl) ABSENT(ps4_net_kernel_owns) ABSENT(ps4_net_kernel_read) ABSENT(ps4_net_kernel_write)
ABSENT(ps4_net_object_kind) ABSENT(ps4_music_player_is_bgm_playing) ABSENT(ps4_rif_license_only_entitlements)
ABSENT(shadnet_client_addr_local) ABSENT(shadnet_client_avatar_url) ABSENT(shadnet_client_bearer_token) ABSENT(shadnet_client_create) ABSENT(shadnet_client_destroy)
ABSENT(shadnet_client_friend_npid) ABSENT(shadnet_client_is_authenticated) ABSENT(shadnet_client_is_connected) ABSENT(shadnet_client_lookup_online_id)
ABSENT(shadnet_client_num_friends) ABSENT(shadnet_client_server_protocol_version) ABSENT(shadnet_client_set_appear_offline) ABSENT(shadnet_client_start)
ABSENT(shadnet_client_stop) ABSENT(shadnet_client_submit) ABSENT(shadnet_client_submit_proto) ABSENT(shadnet_client_user_id)
ABSENT(shadnet_client_wait_for_authenticated) ABSENT(shadnet_client_wait_for_connection) ABSENT(shadnet_probe)
ABSENT(shadpb_arena_free) ABSENT(shadpb_decode) ABSENT(shadpb_str)
const uint64_t shadpb_GetAuthorizationCodeReply_desc[16], shadpb_GetAuthorizationCodeRequest_desc[16], shadpb_LookupOnlineIdReply_desc[16];
