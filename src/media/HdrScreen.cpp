// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "media/HdrScreen.h"

#include <QGuiApplication>
#include <QScreen>

#if defined(GLASSTUBE_COLOR_MANAGEMENT) && QT_CONFIG(wayland)
#include <cstring>
#include <unistd.h>
#include <wayland-client.h>

extern "C" {
#include "color-management-v1-client-protocol.h"
}

namespace
{
struct Asked
{
    wp_color_manager_v1 *manager = nullptr;
    uint32_t max = 0, reference = 0;
    bool luminances = false, done = false, failed = false;
};

void global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t)
{
    auto *a = static_cast<Asked *>(data);
    if (!a->manager && !strcmp(interface, wp_color_manager_v1_interface.name))
        a->manager = static_cast<wp_color_manager_v1 *>(wl_registry_bind(registry, name, &wp_color_manager_v1_interface, 1));
}
void globalRemove(void *, wl_registry *, uint32_t) { }
const wl_registry_listener registryListener {global, globalRemove};

void descFailed(void *data, wp_image_description_v1 *, uint32_t, const char *)
{
    static_cast<Asked *>(data)->failed = true;
}
void descReady(void *, wp_image_description_v1 *, uint32_t) { }
const wp_image_description_v1_listener descListener {descFailed, descReady};

void infoDone(void *data, wp_image_description_info_v1 *)
{
    static_cast<Asked *>(data)->done = true;
}
void infoIcc(void *, wp_image_description_info_v1 *, int32_t fd, uint32_t)
{
    if (fd >= 0)
        ::close(fd);
}
void infoPrimaries(void *, wp_image_description_info_v1 *, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) { }
void infoNamed(void *, wp_image_description_info_v1 *, uint32_t) { }
void infoLuminances(void *data, wp_image_description_info_v1 *, uint32_t, uint32_t max, uint32_t reference)
{
    auto *a = static_cast<Asked *>(data);
    a->max = max;
    a->reference = reference;
    a->luminances = true;
}
void infoTargetLuminance(void *, wp_image_description_info_v1 *, uint32_t, uint32_t) { }
const wp_image_description_info_v1_listener infoListener {
    infoDone, infoIcc, infoPrimaries, infoNamed, infoNamed, infoNamed, infoLuminances, infoPrimaries, infoTargetLuminance, infoNamed, infoNamed,
};
}

// The compositor describes each output's colors with an "image description". Its information comes as a series of
// events (primaries, curve, luminances, ... , then "done"); the luminances are all that is wanted here.
static void askOutput(Asked &a, wl_output *screen, wl_display *display, wl_event_queue *queue)
{
    wp_color_management_output_v1 *output = wp_color_manager_v1_get_output(a.manager, screen);
    wp_image_description_v1 *desc = wp_color_management_output_v1_get_image_description(output);
    wp_image_description_v1_add_listener(desc, &descListener, &a);
    wl_display_roundtrip_queue(display, queue);
    if (!a.failed) {
        wp_image_description_info_v1 *info = wp_image_description_v1_get_information(desc);
        wp_image_description_info_v1_add_listener(info, &infoListener, &a);
        for (int i = 0; i < 4 && !a.done; ++i)
            if (wl_display_roundtrip_queue(display, queue) < 0)
                break;
        // "done" ends the object on the compositor's side; the proxy here is still ours to free
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(info));
    }
    wp_image_description_v1_destroy(desc);
    wp_color_management_output_v1_destroy(output);
}

HdrScreen::Info HdrScreen::of(QScreen *screen)
{
    auto *app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    auto *native = screen ? screen->nativeInterface<QNativeInterface::QWaylandScreen>() : nullptr;
    if (!app || !native || !app->display() || !native->output())
        return {};
    // A queue of its own, so that nothing of Qt's is dispatched from here.
    wl_display *display = app->display();
    wl_event_queue *queue = wl_display_create_queue(display);
    auto *wrapped = static_cast<wl_display *>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapped), queue);
    Asked a;
    wl_registry *registry = wl_display_get_registry(wrapped);
    wl_registry_add_listener(registry, &registryListener, &a);
    wl_display_roundtrip_queue(display, queue); // the registry's globals: the color manager is bound from there
    if (a.manager) {
        askOutput(a, native->output(), display, queue);
        wp_color_manager_v1_destroy(a.manager);
    }
    wl_registry_destroy(registry);
    wl_proxy_wrapper_destroy(wrapped);
    wl_event_queue_destroy(queue);
    return a.luminances ? Info {true, double(a.max), double(a.reference)} : Info {};
}

#else

HdrScreen::Info HdrScreen::of(QScreen *)
{
    return {};
}

#endif
