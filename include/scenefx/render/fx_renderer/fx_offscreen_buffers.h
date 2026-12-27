#ifndef _FX_OFFSCREEN_BUFFERS_H
#define _FX_OFFSCREEN_BUFFERS_H

#include <wlr/types/wlr_output.h>
#include <wlr/util/addon.h>

/**
 * Used to add effect framebuffers per output instead of every output sharing
 * them.
 */
struct fx_offscreen_buffers {
	struct wl_list link; // fx_renderer.offscreen_buffers
	struct wlr_addon addon;

	// Contains the blurred background for tiled windows
	struct fx_framebuffer *optimized_blur_buffer;
	// Contains the non-blurred background for tiled windows. Used for blurring
	// optimized surfaces with an alpha. Just as inefficient as the regular blur.
	struct fx_framebuffer *optimized_no_blur_buffer;
	// Contains the original pixels to draw over the areas where artifact are visible
	struct fx_framebuffer *blur_saved_pixels_buffer;
	// Blur swaps between the two effects buffers every time it scales the image
	// Buffer used for effects
	struct fx_framebuffer *effects_buffer;
	// Swap buffer used for effects
	struct fx_framebuffer *effects_buffer_swapped;

	// What an output with a PQ image description is composited in, before the
	// conversion to PQ. NULL while the output is SDR.
	struct fx_framebuffer *hdr_buffer;
	bool hdr; // whether the last state built was for PQ
	// While a picture of an output in HDR is taken: it is composited like the
	// output's own frames, but ends up in SDR.
	bool capture;
	float sdr_white; // cd/m², or 0 for the default
	float tint[3]; // of a night light, while hdr is set
	struct wlr_output *output;
};

void fx_offscreen_buffers_drop_hdr(struct fx_offscreen_buffers *fbos);
void fx_offscreen_buffers_destroy(struct fx_offscreen_buffers *fbos);
struct fx_offscreen_buffers *fx_offscreen_buffers_try_get(struct wlr_output *output);

#endif
