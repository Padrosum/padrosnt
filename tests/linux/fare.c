// Sanal ekrana gerçek fare olayı gönderir (KWin'in fake-input protokolü). Girdi: "m X Y" ya da "b 0|1"; her satıra "ok" yazar.
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>
#include "fake-input.h"

static struct org_kde_kwin_fake_input* input;

static void found(void* data, struct wl_registry* r, uint32_t name, const char* interface, uint32_t version) {
    if (!strcmp(interface, "org_kde_kwin_fake_input")) input = wl_registry_bind(r, name, &org_kde_kwin_fake_input_interface, version < 4 ? version : 4);
}
static void gone(void* data, struct wl_registry* r, uint32_t name) {}
static const struct wl_registry_listener listener = {found, gone};

int main(void) {
    struct wl_display* d = wl_display_connect(NULL);
    if (!d) return 1;
    wl_registry_add_listener(wl_display_get_registry(d), &listener, NULL);
    wl_display_roundtrip(d);
    if (!input) return 2;
    org_kde_kwin_fake_input_authenticate(input, "PadrosNT", "deneme");
    char line[64];
    int x, y;
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "m %d %d", &x, &y) == 2) org_kde_kwin_fake_input_pointer_motion_absolute(input, wl_fixed_from_int(x), wl_fixed_from_int(y));
        else if (sscanf(line, "b %d", &x) == 1) org_kde_kwin_fake_input_button(input, 0x110 /*BTN_LEFT*/, x);
        wl_display_roundtrip(d);
        puts("ok");
        fflush(stdout);
    }
}
