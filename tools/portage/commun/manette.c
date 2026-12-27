// SPDX-License-Identifier: GPL-2.0-or-later
// libScePad pour un hôte sans macOS. L'état vient de portage_manette (Switch : HID ; ailleurs : fichier de commandes).
#include "ps4_pad.h"
#include "ps4_pad_touch.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { uint32_t boutons; uint8_t lx, ly, rx, ry, l2, r2; } EtatManette;
void portage_manette(EtatManette *e);

static struct { int ouvert, utilisateur, special; } ports[4];
static pthread_mutex_t verrou = PTHREAD_MUTEX_INITIALIZER;
static ps4_pad_touch_tracker doigts = {.next_id = 1};

static uint64_t us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static int valide(int32_t h) { return h >= 1 && h <= 4 && ports[h - 1].ouvert; }
#define REPONSE(v) do { ctx->rax = (uint64_t)(int64_t)(int32_t)(v); SHIM_RETURN(); } while (0)
#define HOTE(a) ((a) ? (void *)(ctx->mem_base + (a)) : NULL)

static int32_t ouvrir(int32_t u, int32_t type, int chercher) {
    int32_t r = ORBIS_PAD_ERROR_INVALID_ARG;
    pthread_mutex_lock(&verrou);
    for (int i = 0; i < 4 && chercher; i++) if (ports[i].ouvert && ports[i].utilisateur == u) { r = i + 1; goto fin; }
    for (int i = 0; i < 4; i++) if (!ports[i].ouvert) { ports[i].ouvert = 1; ports[i].utilisateur = u; ports[i].special = type == 2; r = i + 1; break; }
fin:
    pthread_mutex_unlock(&verrou);
    return r;
}
static int32_t lire(int32_t h, OrbisPadData *d) {
    if (!d) return ORBIS_PAD_ERROR_INVALID_ARG;
    if (!valide(h)) return ORBIS_PAD_ERROR_INVALID_HANDLE;
    memset(d, 0, sizeof *d);
    d->quat.w = 1;
    d->acell.y = 1;
    if (ports[h - 1].special) return 0;
    EtatManette e = {0, 128, 128, 128, 128, 0, 0};
    pthread_mutex_lock(&verrou);
    portage_manette(&e);
    d->buttons = e.boutons;
    d->leftStick = (stick){e.lx, e.ly};
    d->rightStick = (stick){e.rx, e.ry};
    d->analogButtons.l2 = e.boutons & ORBIS_PAD_BUTTON_L2 && !e.l2 ? 255 : e.l2;
    d->analogButtons.r2 = e.boutons & ORBIS_PAD_BUTTON_R2 && !e.r2 ? 255 : e.r2;
    d->connected = d->count = 1;
    d->timestamp = us();
    ps4_pad_touch_input t = {{0, 0}, {0, 0}, false, (e.boutons & ORBIS_PAD_BUTTON_TOUCH_PAD) != 0};
    ps4_pad_touch_update(&doigts, &t, d->timestamp, &d->touch);
    pthread_mutex_unlock(&verrou);
    return 0;
}
static int32_t informer(int32_t h, OrbisPadControllerInformation *i) {
    if (!i) return ORBIS_PAD_ERROR_INVALID_ARG;
    if (!valide(h)) return ORBIS_PAD_ERROR_INVALID_HANDLE;
    memset(i, 0, sizeof *i);
    i->touchPadPixelDensity = PS4_PAD_TOUCH_DENSITY;
    i->touchPadResolutionX = PS4_PAD_TOUCH_RES_X;
    i->touchPadResolutionY = PS4_PAD_TOUCH_RES_Y;
    i->deadZoneLeft = i->deadZoneRight = 1;
    i->connected = i->connectedCount = !ports[h - 1].special;
    return 0;
}

void shim_scePadInit(GuestContext *ctx) { REPONSE(0); }
void shim_scePadOpen(GuestContext *ctx) { REPONSE(ouvrir((int32_t)ctx->rdi, (int32_t)ctx->rsi, 0)); }
void shim_scePadOpenExt(GuestContext *ctx) { REPONSE(ouvrir((int32_t)ctx->rdi, (int32_t)ctx->rsi, 0)); }
void shim_scePadGetHandle(GuestContext *ctx) { REPONSE(ouvrir((int32_t)ctx->rdi, (int32_t)ctx->rsi, 1)); }
void shim_scePadClose(GuestContext *ctx) { if (valide((int32_t)ctx->rdi)) ports[ctx->rdi - 1].ouvert = 0; REPONSE(0); }
void shim_scePadReadState(GuestContext *ctx) { REPONSE(lire((int32_t)ctx->rdi, HOTE(ctx->rsi))); }
void shim_scePadRead(GuestContext *ctx) { const int32_t r = lire((int32_t)ctx->rdi, HOTE(ctx->rsi)); REPONSE(r ? r : 1); }
void shim_scePadGetControllerInformation(GuestContext *ctx) { REPONSE(informer((int32_t)ctx->rdi, HOTE(ctx->rsi))); }
void shim_scePadGetExtControllerInformation(GuestContext *ctx) {
    OrbisPadExtendedControllerInformation *i = HOTE(ctx->rsi);
    if (i) memset(i, 0, sizeof *i);
    REPONSE(informer((int32_t)ctx->rdi, i ? &i->base : NULL));
}
#define SANS_EFFET(nom) void shim_##nom(GuestContext *ctx) { REPONSE(0); }
SANS_EFFET(scePadSetVibration) SANS_EFFET(scePadSetLightBar) SANS_EFFET(scePadResetLightBar) SANS_EFFET(scePadResetOrientation)
SANS_EFFET(scePadSetMotionSensorState) SANS_EFFET(scePadSetTiltCorrectionState) SANS_EFFET(scePadSetAngularVelocityDeadbandState)
SANS_EFFET(scePadEnableSpecificDeviceClass)
void shim_scePadDeviceClassGetExtendedInformation(GuestContext *ctx) { if (ctx->rsi) memset(HOTE(ctx->rsi), 0, 64); REPONSE(0); }
void shim_scePadDeviceClassParseData(GuestContext *ctx) { if (ctx->rdx) memset(HOTE(ctx->rdx), 0, 64); REPONSE(0); }
void shim_sceKernelGetOpenPsId(GuestContext *ctx) {
    for (int i = 0; ctx->rdi && i < 16; i++) ctx->mem_base[ctx->rdi + (uint64_t)i] = (uint8_t)(i + 1);
    REPONSE(0);
}

// PS4_PAD_CTL : « p <masque hexa> <ms> » appuie, « w <ms> » attend, ajoutés au fichier pendant la partie.
void portage_manette_fichier(EtatManette *e) {
    static FILE *f;
    static uint64_t fin;
    static uint32_t masque;
    char l[128];
    if (!f && (!getenv("PS4_PAD_CTL") || !(f = fopen(getenv("PS4_PAD_CTL"), "r")))) return;
    if (us() >= fin) {
        masque = 0;
        clearerr(f);
        const long ici = ftell(f);
        if (fgets(l, sizeof l, f)) {
            if (!strchr(l, '\n')) fseek(f, ici, SEEK_SET);
            else {
                char *s = l + 1;
                if (l[0] == 'p') masque = (uint32_t)strtoul(s, &s, 16);
                fin = us() + strtoul(s, NULL, 10) * 1000;
            }
        }
    }
    e->boutons |= masque;
}
#ifndef __SWITCH__
void portage_manette(EtatManette *e) { portage_manette_fichier(e); }
#endif
