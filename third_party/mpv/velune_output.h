// Private to Velune's build of libmpv. Install before mpv_initialize; the
// callback owner must outlive mpv_terminate_destroy. All calls run on the VO.
#pragma once
#include <mpv/client.h>
#include <libplacebo/vulkan.h>
#include <libplacebo/swapchain.h>

#ifdef __cplusplus
extern "C" {
#endif
struct velune_output {
    void *opaque;
    const char *display_type;
    void *display;
    void (*bind)(void *, void *vo, void (*wake)(void *));
    void (*size)(void *, int *width, int *height);
    bool (*begin)(void *, pl_vulkan, int width, int height, struct pl_swapchain_frame *);
    bool (*present)(void *);
    void (*reset)(void *);
};

MPV_EXPORT void velune_set_output(mpv_handle *, const struct velune_output *);
#ifdef __cplusplus
}
#endif
