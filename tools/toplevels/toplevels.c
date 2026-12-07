// toplevels — ext-foreign-toplevel-list ile pencereleri listeler: "kimlik<TAB>app_id<TAB>başlık".
// Kimlik grim -T ile tek pencere yakalamak için (pencere görünmese de, ör. gizli özel çalışma alanında).
// Derleme: tools/toplevels/build.sh
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wayland-client.h>
#include "ext-foreign-toplevel-list-v1-client-protocol.h"

struct item { char *id, *app, *title; struct item *next; };
static struct item *items;
static struct ext_foreign_toplevel_list_v1 *list;

static struct item *of(void *data) { return data; }
static void h_closed(void *d, struct ext_foreign_toplevel_handle_v1 *h) { (void)d; (void)h; }
static void h_done(void *d, struct ext_foreign_toplevel_handle_v1 *h) { (void)d; (void)h; }
static void h_title(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *t) { (void)h; free(of(d)->title); of(d)->title = strdup(t); }
static void h_app(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *a) { (void)h; free(of(d)->app); of(d)->app = strdup(a); }
static void h_id(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *i) { (void)h; free(of(d)->id); of(d)->id = strdup(i); }
static const struct ext_foreign_toplevel_handle_v1_listener hl = { h_closed, h_done, h_title, h_app, h_id };

static void l_toplevel(void *d, struct ext_foreign_toplevel_list_v1 *l, struct ext_foreign_toplevel_handle_v1 *h) {
    (void)d; (void)l;
    struct item *it = calloc(1, sizeof *it);
    it->next = items; items = it;
    ext_foreign_toplevel_handle_v1_add_listener(h, &hl, it);
}
static void l_finished(void *d, struct ext_foreign_toplevel_list_v1 *l) { (void)d; (void)l; }
static const struct ext_foreign_toplevel_list_v1_listener ll = { l_toplevel, l_finished };

static void g_add(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t v) {
    (void)d; (void)v;
    if (!strcmp(iface, ext_foreign_toplevel_list_v1_interface.name))
        list = wl_registry_bind(r, name, &ext_foreign_toplevel_list_v1_interface, 1);
}
static void g_rm(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener rl = { g_add, g_rm };

int main(void) {
    struct wl_display *dpy = wl_display_connect(NULL);
    if (!dpy) { fprintf(stderr, "wayland bağlantısı yok\n"); return 1; }
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &rl, NULL);
    wl_display_roundtrip(dpy);
    if (!list) { fprintf(stderr, "ext-foreign-toplevel-list desteklenmiyor\n"); return 1; }
    ext_foreign_toplevel_list_v1_add_listener(list, &ll, NULL);
    wl_display_roundtrip(dpy);
    wl_display_roundtrip(dpy);
    for (struct item *it = items; it; it = it->next)
        printf("%s\t%s\t%s\n", it->id ? it->id : "", it->app ? it->app : "", it->title ? it->title : "");
    return 0;
}
