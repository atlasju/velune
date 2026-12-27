// Offscreen gpu-next context. The consumer supplies a real render target
// instead of a presentation surface. No window-system objects cross threads.
#include "common/global.h"
#include "video/out/placebo/utils.h"
#include "context.h"
#include "utils.h"
#include "velune_output.h"

static void wake(void *vo)
{
    vo_wakeup(vo);
}

static void uninit(struct ra_ctx *ctx)
{
    const struct velune_output *out = ctx->global->velune;
    out->bind(out->opaque, NULL, NULL);
    out->reset(out->opaque);
    ra_vk_ctx_uninit(ctx);
    mpvk_uninit(ctx->priv);
}

static bool init(struct ra_ctx *ctx)
{
    const struct velune_output *out = ctx->global->velune;
    if (!out || ctx->opts.probing)
        return false;
    struct mpvk_ctx *vk = ctx->priv = talloc_zero(ctx, struct mpvk_ctx);
    vk->pllog = mppl_log_create(ctx, ctx->log);
    if (vk->pllog)
        vk->vkinst = pl_vk_inst_create(vk->pllog, pl_vk_inst_params());
    if (!vk->vkinst || !ra_vk_ctx_init(ctx, vk, (struct ra_ctx_params){0},
                                      VK_PRESENT_MODE_FIFO_KHR)) {
        mpvk_uninit(vk);
        return false;
    }
    // Let VA-API use the compositor/GPU selected by the desktop without
    // requiring a download to CPU memory between decode and rendering.
    if (out->display && out->display_type)
        ra_add_native_resource(ctx->ra, out->display_type, out->display);
    out->bind(out->opaque, ctx->vo, wake);
    return true;
}

static bool reconfig(struct ra_ctx *ctx)
{
    const struct velune_output *out = ctx->global->velune;
    out->size(out->opaque, &ctx->vo->dwidth, &ctx->vo->dheight);
    return true;
}

static int control(struct ra_ctx *ctx, int *events, int request, void *data)
{
    if (request != VOCTRL_CHECK_EVENTS)
        return VO_NOTIMPL;
    int w = ctx->vo->dwidth, h = ctx->vo->dheight;
    reconfig(ctx);
    if (w != ctx->vo->dwidth || h != ctx->vo->dheight)
        *events |= VO_EVENT_RESIZE | VO_EVENT_EXPOSE;
    return VO_TRUE;
}

const struct ra_ctx_fns ra_ctx_velune = {
    .type = "vulkan", .name = "velune", .description = "Velune Vulkan textures",
    .reconfig = reconfig, .control = control, .init = init, .uninit = uninit,
};
