#ifndef FX_RENDER_PASS_H
#define FX_RENDER_PASS_H

#include <scenefx/render/pass.h>
#include <stdbool.h>
#include <wlr/render/pass.h>
#include <wlr/util/box.h>
#include <wlr/render/interface.h>

struct fx_render_texture_options fx_render_texture_options_default(
		const struct wlr_render_texture_options *base);

struct fx_render_rect_options fx_render_rect_options_default(
		const struct wlr_render_rect_options *base);

struct fx_gles_render_pass *fx_begin_buffer_pass(struct fx_framebuffer *buffer,
	struct wlr_egl_context *prev_ctx, struct fx_render_timer *timer,
	struct wlr_drm_syncobj_timeline *signal_timeline, uint64_t signal_point);

// SDR white where nothing else is asked for, in cd/m²: what PQ content assumes.
#define FX_DEFAULT_SDR_WHITE 203.0f

/**
 * Composite the pass for an output with a PQ image description: in a
 * floating-point buffer of the output, converted to PQ on submit.
 * Must come before fx_render_pass_init_offscreen_buffers. The damage grows to
 * the whole buffer where the floating-point one is new.
 */
bool fx_render_pass_begin_hdr(struct wlr_render_pass *render_pass,
	struct wlr_output *output, float sdr_white,
	const float tint[static 3], pixman_region32_t *damage);

#endif
