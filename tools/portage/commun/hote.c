// SPDX-License-Identifier: GPL-2.0-or-later
// Ce que PS4Recomp confiait à macOS (Metal, fenêtres, réglages), pour un hôte sans interface : le rendu passe par
// rendu.h, les dialogues répondent seuls, la caméra et le clavier n'existent pas.
#include "recomp_runtime.h"
#include "ps4_camera.h"
#include "ps4_error_dialog.h"
#include "ps4_game_custom_data_dialog.h"
#include "ps4_gnm_metal.h"
#include "ps4_gnmdriver.h"
#include "ps4_ime_dialog_ui.h"
#include "ps4_ime_ui.h"
#include "ps4_invitation_dialog.h"
#include "ps4_metal_screen.h"
#include "ps4_msg_dialog.h"
#include "ps4_np_commerce.h"
#include "ps4_np_profile_dialog.h"
#include "rendu.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __SWITCH__
#include "memoire.h"
#else
#define portage_blocs NULL
static bool portage_placer(uint64_t a, uint64_t n) { (void)a; (void)n; return true; }
#endif

static void journal(const char *l) { fprintf(stderr, "%s\n", l); }
int portage_rendu(GuestContext *ctx) {
    const RenduConfig c = {ctx->mem_base, portage_blocs, portage_placer, ps4_gnm_signal_interrupt, journal, 1};
    return rendu_init(&c);
}

int32_t ps4_gnm_metal_process_command_buffers(GuestContext *ctx, uint32_t n, const uint64_t *dcb, const uint32_t *dn,
                                              const uint64_t *ccb, const uint32_t *cn) {
    (void)ctx;
    rendu_graphique(n, dcb, dn, ccb, cn);
    return 0;
}
int32_t ps4_gnm_metal_process_compute_packets(GuestContext *ctx, const uint32_t *mots, uint32_t n, uint32_t tuyau, uint32_t file,
                                              uint32_t *lecture, uint32_t anneau, uint32_t debut) {
    const RenduCalcul c = {file, tuyau, (uint64_t)((const uint8_t *)mots - ctx->mem_base), n,
                           lecture ? (uint64_t)((uint8_t *)lecture - ctx->mem_base) : 0, (debut + n) % anneau};
    rendu_calcul(&c);
    return 1; // le rendu avance lui-même la position de lecture
}
void ps4_gnm_metal_reset_compute_queue(uint32_t file) { (void)file; }
void ps4_gnm_metal_destroy(void) { rendu_fin(); }
void ps4_gnm_metal_flip_label_released(void) { rendu_etiquette_changee(); }
int ps4_gnm_metal_present(GuestContext *ctx, uint64_t a, uint32_t l, uint32_t h, uint32_t pas, uint32_t pavage, uint32_t format,
                          void (*atteint)(void *), void (*affiche)(void *), void *donnee) {
    (void)ctx; (void)l; (void)h; (void)pas; (void)pavage; (void)format;
    rendu_presenter(a, atteint, affiche, donnee);
    return 1;
}
int ps4_gnm_read_display_cpu(GuestContext *ctx, uint64_t a, uint32_t l, uint32_t h, uint32_t pas, uint32_t pavage, uint32_t format, uint8_t *s) {
    (void)ctx; (void)a; (void)l; (void)h; (void)pas; (void)pavage; (void)format; (void)s;
    return 0;
}
void ps4_gnm_guest_remapped(uint64_t a, uint64_t n) { (void)a; (void)n; }
void ps4_gnm_notify_cpu_write(uint64_t a, uint64_t n) { rendu_memoire_ecrite(a, n); }

int ps4_metal_screen_init(int l, int h, const char *t) { (void)l; (void)h; (void)t; return 1; }
int ps4_metal_screen_present_frame(const void *p, size_t pas, int l, int h) { (void)p; (void)pas; (void)l; (void)h; return 1; }
void ps4_metal_screen_destroy(void) {}
void ps4_metal_screen_set_gamma(float g) { (void)g; }
void ps4_metal_screen_set_guest_flip_mode(int m) { (void)m; }
void ps4_metal_screen_set_guest_flip_rate(int r) { (void)r; }
void ps4_metal_screen_set_hold_depth(int n) { (void)n; }
void ps4_keyboard_destroy(void) {}
void ps4_host_run_main_loop(void) { for (;;) sleep(3600); }

void ps4_host_settings_init(void) {}
int ps4_host_choose_language(void) { return 2; } // français
int ps4_host_setting_pro_mode(void) { return 0; }
int ps4_host_setting_vibration(void) { return 0; }

int32_t ps4_camera_capture_device_count(void) { return 0; }
bool ps4_camera_capture_open(int32_t i) { (void)i; return false; }
bool ps4_camera_capture_acquire(uint8_t *d) { (void)d; return false; }
void ps4_camera_capture_close(void) {}

bool ps4_error_dialog_ui_show(uint32_t s, const char *m) { (void)s; fprintf(stderr, "[dialogue] erreur : %s\n", m); return false; }
void ps4_error_dialog_ui_dismiss(void) {}
bool ps4_msg_dialog_ui_show(const MsgDialogView *v) { (void)v; fprintf(stderr, "[dialogue] message\n"); return false; }
void ps4_msg_dialog_ui_dismiss(void) {}
void ps4_msg_dialog_ui_progress(uint32_t s, const char *m, uint32_t v) { (void)s; (void)m; (void)v; }
bool ps4_gcdd_ui_show(const GcddView *v) { (void)v; return false; }
void ps4_gcdd_ui_dismiss(void) {}
bool ps4_ime_ui_show(const ImeView *v) { (void)v; return false; }
void ps4_ime_ui_dismiss(void) {}
void ps4_ime_ui_set_caret(uint32_t s, uint32_t c) { (void)s; (void)c; }
void ps4_ime_ui_set_text(uint32_t s, const uint16_t *t, uint32_t n, uint32_t c) { (void)s; (void)t; (void)n; (void)c; }
bool ps4_ime_dialog_ui_show(const ImeDialogView *v) { (void)v; return false; }
void ps4_ime_dialog_ui_dismiss(void) {}
void ps4_ime_dialog_ui_set_text(uint32_t s, const uint16_t *t, uint32_t n, uint32_t c) { (void)s; (void)t; (void)n; (void)c; }
bool ps4_invitation_dialog_ui_show(const InvitationDialogView *v) { (void)v; return false; }
void ps4_invitation_dialog_ui_dismiss(void) {}
bool ps4_np_commerce_ui_show(const NpCommerceView *v) { (void)v; return false; }
void ps4_np_commerce_ui_dismiss(void) {}
void ps4_np_commerce_ui_icon(bool m, int32_t p, int32_t d) { (void)m; (void)p; (void)d; }
bool ps4_np_profile_dialog_ui_show(const NpProfileDialogView *v) { (void)v; return false; }
void ps4_np_profile_dialog_ui_dismiss(void) {}
