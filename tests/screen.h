#ifndef TESTS_SCREEN_H
#define TESTS_SCREEN_H

#include "fixture.h"

#include <wlr/interfaces/wlr_output.h>
#include <wlr/render/swapchain.h>

#include "scenefx/types/wlr_scene.h"

#define TARGET DRM_FORMAT_ABGR2101010 // NVIDIA cannot read back the one without alpha
#define READ DRM_FORMAT_ABGR2101010

// One output with a scene. The description of the output is staged and never
// committed: the headless backend takes none.
struct screen {
	struct fixture *f;
	struct wlr_output *output;
	struct wlr_scene *scene;
	struct wlr_scene_output *scene_output;
	struct wlr_swapchain *swapchain;
};

static inline bool screen_init(struct screen *s, struct fixture *f) {
	*s = (struct screen){ .f = f };
	s->output = wlr_headless_add_output(f->backend, SIZE, SIZE);
	const struct wlr_drm_format *format = wlr_drm_format_set_get(
		f->renderer->impl->get_render_formats(f->renderer), TARGET);
	if (!wlr_output_init_render(s->output, f->allocator, f->renderer) || format == NULL) {
		return false;
	}
	s->swapchain = wlr_swapchain_create(f->allocator, SIZE, SIZE, format);
	s->scene = wlr_scene_create();
	s->scene_output = wlr_scene_output_create(s->scene, s->output);
	return s->swapchain != NULL && s->scene_output != NULL;
}

static inline void screen_finish(struct screen *s) {
	wlr_scene_node_destroy(&s->scene->tree.node);
	wlr_swapchain_destroy(s->swapchain);
	wlr_output_destroy(s->output);
}

// Draws a frame and returns its buffer, locked.
static inline struct wlr_buffer *screen_draw(struct screen *s, bool hdr) {
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	if (hdr) {
		wlr_output_state_set_image_description(&state, &(struct wlr_output_image_description){
			.primaries = WLR_COLOR_NAMED_PRIMARIES_BT2020,
			.transfer_function = WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ,
		});
	}
	struct wlr_buffer *buffer = NULL;
	if (wlr_scene_output_build_state(s->scene_output, &state,
			&(struct wlr_scene_output_state_options){ .swapchain = s->swapchain }) &&
			state.buffer != NULL) {
		buffer = wlr_buffer_lock(state.buffer);
	}
	wlr_output_state_finish(&state);
	return buffer;
}

static inline bool screen_shows(struct screen *s, bool hdr, const char *what, const int want[static 3]) {
	int got[3] = { 0 };
	struct wlr_buffer *buffer = screen_draw(s, hdr);
	if (buffer == NULL || !read_middle(s->f, buffer, READ, got)) {
		fprintf(stderr, "FAIL %s: no frame\n", what);
		return false;
	}
	wlr_buffer_unlock(buffer);
	return near(what, got, want, 2);
}

#endif
