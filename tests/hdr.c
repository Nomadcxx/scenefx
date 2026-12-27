#include "fixture.h"

#include <string.h>
#include <wlr/interfaces/wlr_output.h>
#include <wlr/render/color.h>
#include <wlr/render/swapchain.h>

#include "render/color.h"
#include "scenefx/render/fx_renderer/fx_offscreen_buffers.h"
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

static bool screen_init(struct screen *s, struct fixture *f) {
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

static void screen_finish(struct screen *s) {
	wlr_scene_node_destroy(&s->scene->tree.node);
	wlr_swapchain_destroy(s->swapchain);
	wlr_output_destroy(s->output);
}

// Draws a frame and returns its buffer, locked.
static struct wlr_buffer *screen_draw(struct screen *s, bool hdr) {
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

static bool screen_shows(struct screen *s, bool hdr, const char *what, const int want[static 3]) {
	int got[3];
	struct wlr_buffer *buffer = screen_draw(s, hdr);
	if (buffer == NULL || !read_middle(s->f, buffer, READ, got)) {
		fprintf(stderr, "FAIL %s: no frame\n", what);
		return false;
	}
	wlr_buffer_unlock(buffer);
	return near(what, got, want, 2);
}

struct pixel_buffer {
	struct wlr_buffer base;
	uint32_t pixels[SIZE * SIZE];
};

static void pixel_buffer_destroy(struct wlr_buffer *base) {
	struct pixel_buffer *buffer = wl_container_of(base, buffer, base);
	wlr_buffer_finish(base);
	free(buffer);
}

static bool pixel_buffer_begin(struct wlr_buffer *base, uint32_t flags,
		void **data, uint32_t *format, size_t *stride) {
	struct pixel_buffer *buffer = wl_container_of(base, buffer, base);
	*data = buffer->pixels;
	*format = DRM_FORMAT_XBGR2101010;
	*stride = SIZE * 4;
	return true;
}

static void pixel_buffer_end(struct wlr_buffer *base) {
}

static const struct wlr_buffer_impl pixel_buffer_impl = {
	.destroy = pixel_buffer_destroy,
	.begin_data_ptr_access = pixel_buffer_begin,
	.end_data_ptr_access = pixel_buffer_end,
};

// A window of one PQ grey that covers the output.
static struct wlr_scene_buffer *add_pq_window(struct screen *s, uint32_t code) {
	struct pixel_buffer *buffer = calloc(1, sizeof(*buffer));
	wlr_buffer_init(&buffer->base, &pixel_buffer_impl, SIZE, SIZE);
	for (int i = 0; i < SIZE * SIZE; i++) {
		buffer->pixels[i] = code << 20 | code << 10 | code;
	}
	struct wlr_scene_buffer *window = wlr_scene_buffer_create(&s->scene->tree, &buffer->base);
	wlr_buffer_drop(&buffer->base);
	wlr_scene_buffer_set_transfer_function(window, WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ);
	wlr_scene_buffer_set_primaries(window, WLR_COLOR_NAMED_PRIMARIES_BT2020);
	return window;
}

static bool test_sdr_colours(struct fixture *f) {
	const struct { const char *name; float in[4]; float nits; int want[3]; } cases[] = {
		{"white", {1, 1, 1, 1}, 203, {594, 594, 594}},
		{"grey", {0.5, 0.5, 0.5, 1}, 203, {438, 438, 438}},
		{"red", {1, 0, 0, 1}, 203, {545, 335, 225}},
		{"black", {0, 0, 0, 1}, 203, {0, 0, 0}},
		{"white at 400 cd/m2", {1, 1, 1, 1}, 400, {668, 668, 668}},
	};
	struct screen s;
	if (!screen_init(&s, f)) {
		return false;
	}
	struct wlr_scene_rect *rect =
		wlr_scene_rect_create(&s.scene->tree, SIZE, SIZE, cases[0].in);
	bool ok = true;
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		wlr_scene_rect_set_color(rect, cases[i].in);
		wlr_scene_output_set_sdr_white(s.scene_output, cases[i].nits);
		ok &= screen_shows(&s, true, cases[i].name, cases[i].want);
	}
	screen_finish(&s);
	return ok;
}

// PQ content keeps its own brightness, whatever SDR white is.
static bool test_pq_window(struct fixture *f) {
	bool ok = true;
	const int codes[] = {520, 637, 769};
	for (int i = 0; i < 6; i++) {
		struct screen s;
		if (!screen_init(&s, f)) {
			return false;
		}
		int code = codes[i % 3];
		wlr_scene_output_set_sdr_white(s.scene_output, i < 3 ? 203 : 400);
		add_pq_window(&s, code);
		ok &= screen_shows(&s, true, "PQ window", (int[]){code, code, code});
		screen_finish(&s);
	}
	return ok;
}

static bool test_blur_keeps_highlights(struct fixture *f) {
	struct screen s;
	if (!screen_init(&s, f)) {
		return false;
	}
	add_pq_window(&s, 769);
	wlr_scene_set_blur_data(s.scene, 2, 4, 0, 1, 1, 1);
	wlr_scene_blur_create(&s.scene->tree, SIZE, SIZE);
	bool ok = screen_shows(&s, true, "blur over a highlight", (int[]){769, 769, 769});
	screen_finish(&s);
	return ok;
}

// Buffers take turns, and each is brought up to date only where it is old.
static bool test_partial_redraw(struct fixture *f) {
	struct screen s;
	if (!screen_init(&s, f)) {
		return false;
	}
	wlr_scene_rect_create(&s.scene->tree, SIZE, SIZE, (float[]){1, 1, 1, 1});
	struct wlr_scene_rect *box =
		wlr_scene_rect_create(&s.scene->tree, 8, 8, (float[]){0, 0, 0, 1});
	struct wlr_buffer *shown[4];
	bool ok = true;
	for (int i = 0; i < 4; i++) {
		bool middle = i % 2 == 1;
		int at = middle ? SIZE / 2 - 4 : 0;
		wlr_scene_node_set_position(&box->node, at, at);
		shown[i] = screen_draw(&s, true);
		int got[3], want = middle ? 0 : 594;
		ok &= shown[i] != NULL && read_middle(f, shown[i], READ, got) &&
			near("partial redraw", got, (int[]){want, want, want}, 2);
		if (i > 0) {
			ok &= shown[i] != shown[i - 1];
			wlr_buffer_unlock(shown[i - 1]);
		}
	}
	wlr_buffer_unlock(shown[3]);
	screen_finish(&s);
	return ok;
}

// Whether no channel of a pixel differs by more than `by` of 1023.
static bool similar_pixels(struct fixture *f, struct wlr_buffer *a, struct wlr_buffer *b, int by) {
	static uint32_t pixels[2][SIZE * SIZE];
	struct wlr_buffer *buffers[] = {a, b};
	for (int i = 0; i < 2; i++) {
		struct wlr_texture *texture = wlr_texture_from_buffer(f->renderer, buffers[i]);
		if (texture == NULL || !wlr_texture_read_pixels(texture, &(struct wlr_texture_read_pixels_options){
				.data = pixels[i], .format = READ, .stride = SIZE * 4 })) {
			return false;
		}
		wlr_texture_destroy(texture);
	}
	for (int i = 0; i < SIZE * SIZE; i++) {
		for (int shift = 0; shift < 30; shift += 10) {
			if (abs((int)(pixels[0][i] >> shift & 1023) - (int)(pixels[1][i] >> shift & 1023)) > by) {
				return false;
			}
		}
	}
	return true;
}

static bool same_pixels(struct fixture *f, struct wlr_buffer *a, struct wlr_buffer *b) {
	return similar_pixels(f, a, b, 0);
}

static void add_desktop(struct screen *s) {
	wlr_scene_rect_create(&s->scene->tree, SIZE, SIZE, (float[]){0.1, 0.4, 0.7, 1});
	// Drawn only once it is marked
	wlr_scene_optimized_blur_mark_dirty(
		wlr_scene_optimized_blur_create(&s->scene->tree, SIZE, SIZE));
	struct wlr_scene_blur *blur = wlr_scene_blur_create(&s->scene->tree, SIZE / 2, SIZE / 2);
	wlr_scene_blur_set_should_only_blur_bottom_layer(blur, true);
	struct wlr_scene_rect *glass = wlr_scene_rect_create(&s->scene->tree,
		SIZE / 2, SIZE / 2, (float[]){0.2, 0, 0, 0.5});
	wlr_scene_node_set_position(&glass->node, 8, 8);
}

static bool test_back_to_sdr(struct fixture *f) {
	struct screen before, after;
	if (!screen_init(&before, f) || !screen_init(&after, f)) {
		return false;
	}
	add_desktop(&before);
	add_desktop(&after);
	struct wlr_buffer *want = screen_draw(&before, false);
	bool ok = true;
	for (int i = 0; i < 2; i++) {
		struct wlr_buffer *hdr = screen_draw(&after, true);
		struct wlr_buffer *got = screen_draw(&after, false);
		if (hdr == NULL || got == NULL || same_pixels(f, hdr, want) || !same_pixels(f, got, want)) {
			fprintf(stderr, "FAIL back to SDR, round %d: the frame differs, or HDR did not\n", i);
			ok = false;
		}
		wlr_buffer_unlock(hdr);
		wlr_buffer_unlock(got);
	}
	if (fx_offscreen_buffers_try_get(after.output)->hdr_buffer != NULL) {
		fprintf(stderr, "FAIL back to SDR: the HDR buffer is still there\n");
		ok = false;
	}
	wlr_buffer_unlock(want);
	screen_finish(&before);
	screen_finish(&after);
	return ok;
}

// A picture taken of an HDR output is the SDR desktop, and costs the output
// nothing: no redraw, and none of its buffers.
// Its blur is done in floating point rather than in eight bits, which makes up
// to two steps of the latter.
static bool test_capture(struct fixture *f) {
	struct screen sdr, screen;
	if (!screen_init(&sdr, f) || !screen_init(&screen, f)) {
		return false;
	}
	add_desktop(&sdr);
	add_desktop(&screen);
	struct wlr_buffer *want = screen_draw(&sdr, false);
	wlr_scene_output_set_sdr_white(screen.scene_output, 300);
	struct wlr_buffer *before = screen_draw(&screen, true);
	struct fx_offscreen_buffers *fbos = fx_offscreen_buffers_try_get(screen.output);
	struct fx_framebuffer *composited = fbos->hdr_buffer;
	struct fx_framebuffer *blurred = fbos->optimized_blur_buffer;

	bool ok = true;
	for (int i = 0; i < 2; i++) {
		struct wlr_swapchain *own = wlr_swapchain_create(f->allocator, SIZE, SIZE,
			&screen.swapchain->format);
		struct wlr_output_state state;
		wlr_output_state_init(&state);
		bool built = wlr_scene_output_build_capture(screen.scene_output, &state,
			&(struct wlr_scene_output_state_options){ .swapchain = own });
		if (!built || state.buffer == NULL || !similar_pixels(f, state.buffer, want, 8)) {
			fprintf(stderr, "FAIL capture %d: not the SDR desktop\n", i);
			ok = false;
		}
		wlr_output_state_finish(&state);
		wlr_swapchain_destroy(own);
		if (pixman_region32_not_empty(&screen.scene_output->damage_ring.current)) {
			fprintf(stderr, "FAIL capture %d: the output has to be drawn again\n", i);
			ok = false;
		}
		if (fbos->hdr_buffer != composited || fbos->optimized_blur_buffer != blurred) {
			fprintf(stderr, "FAIL capture %d: the output lost its buffers\n", i);
			ok = false;
		}
	}
	struct wlr_buffer *after = screen_draw(&screen, true);
	if (before == NULL || after == NULL || !same_pixels(f, before, after)) {
		fprintf(stderr, "FAIL capture: the output differs after it\n");
		ok = false;
	}
	wlr_buffer_unlock(want);
	wlr_buffer_unlock(before);
	wlr_buffer_unlock(after);
	screen_finish(&sdr);
	screen_finish(&screen);
	return ok;
}

// Highlights roll off in a picture as they do on an SDR output, not clipped.
static bool test_capture_highlights(struct fixture *f) {
	struct screen sdr, screen;
	if (!screen_init(&sdr, f) || !screen_init(&screen, f)) {
		return false;
	}
	add_pq_window(&sdr, 700);
	add_pq_window(&screen, 700);
	struct wlr_buffer *want = screen_draw(&sdr, false);
	struct wlr_buffer *shown = screen_draw(&screen, true);
	struct wlr_swapchain *own = wlr_swapchain_create(f->allocator, SIZE, SIZE,
		&screen.swapchain->format);
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	bool ok = wlr_scene_output_build_capture(screen.scene_output, &state,
		&(struct wlr_scene_output_state_options){ .swapchain = own }) &&
		state.buffer != NULL && similar_pixels(f, state.buffer, want, 2);
	if (!ok) {
		fprintf(stderr, "FAIL capture: highlights differ from an SDR output\n");
	}
	wlr_output_state_finish(&state);
	wlr_swapchain_destroy(own);
	wlr_buffer_unlock(want);
	wlr_buffer_unlock(shown);
	screen_finish(&sdr);
	screen_finish(&screen);
	return ok;
}

// The pointer has a plane of its own, drawn as wlroots does it.
static bool test_pointer(struct fixture *f) {
	float matrix[9] = {0};
	struct wlr_color_transform *steps[] = {
		wlr_color_transform_init_matrix(matrix),
		wlr_color_transform_init_linear_to_inverse_eotf(WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ),
	};
	struct wlr_color_transform *transform = wlr_color_transform_init_pipeline(steps, 2);
	struct wlr_buffer *target = create_target(f, DRM_FORMAT_ABGR8888);
	struct wlr_texture *texture = solid_texture(f, (int[]){1023, 1023, 1023});
	struct wlr_render_pass *pass = wlr_renderer_begin_buffer_pass(f->renderer, target,
		&(struct wlr_buffer_pass_options){ .color_transform = transform });
	wlr_render_pass_add_texture(pass, &(struct wlr_render_texture_options){ .texture = texture });
	int got[3];
	bool ok = wlr_render_pass_submit(pass) && read_middle(f, target, DRM_FORMAT_ABGR8888, got) &&
		near("pointer", got, (int[]){148, 148, 148}, 1); // 594 of 1023
	wlr_texture_destroy(texture);
	wlr_buffer_drop(target);
	wlr_color_transform_unref(transform);
	wlr_color_transform_unref(steps[0]);
	wlr_color_transform_unref(steps[1]);
	return ok;
}

// As a night light sets it: straight ramps up to each channel's strength.
static void set_tint(struct screen *s, const float strength[static 3]) {
	uint16_t table[3][16];
	for (int c = 0; c < 3; c++) {
		for (int i = 0; i < 16; i++) {
			table[c][i] = 65535 * strength[c] * i / 15;
		}
	}
	wlr_color_transform_unref(s->scene_output->gamma_lut_color_transform);
	s->scene_output->gamma_lut_color_transform =
		wlr_color_transform_init_lut_3x1d(16, table[0], table[1], table[2]);
	s->scene_output->gamma_lut_changed = true;
}

static bool takes_all(struct wlr_output *output, const struct wlr_output_state *state) {
	return true;
}

// A tint looks in HDR as it does in SDR, and the table stays off the hardware,
// which would apply it to PQ.
static bool test_tint(struct fixture *f) {
	const struct { const char *name; float tint[3]; } cases[] = {
		{"tint", {1, 0.8, 0.5}},
		{"tint changed", {1, 0.5, 0.25}},
		{"tint off", {1, 1, 1}},
	};
	struct screen plain, tinted;
	if (!screen_init(&plain, f) || !screen_init(&tinted, f)) {
		return false;
	}
	struct wlr_scene_rect *want =
		wlr_scene_rect_create(&plain.scene->tree, SIZE, SIZE, (float[]){1, 1, 1, 1});
	wlr_scene_rect_create(&tinted.scene->tree, SIZE, SIZE, (float[]){1, 1, 1, 1});
	bool ok = true;
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const float *t = cases[i].tint;
		wlr_scene_rect_set_color(want, (float[]){t[0], t[1], t[2], 1});
		int rgb[3];
		struct wlr_buffer *buffer = screen_draw(&plain, true);
		ok &= buffer != NULL && read_middle(f, buffer, READ, rgb);
		wlr_buffer_unlock(buffer);
		set_tint(&tinted, t);
		ok &= screen_shows(&tinted, true, cases[i].name, rgb);
	}

	// The headless backend has no table, and takes no description.
	struct wlr_output_impl impl = *tinted.output->impl;
	const struct wlr_output_impl *headless = tinted.output->impl;
	impl.test = takes_all;
	tinted.output->impl = &impl;
	tinted.output->enabled = true;
	tinted.output->supported_primaries = WLR_COLOR_NAMED_PRIMARIES_BT2020;
	tinted.output->supported_transfer_functions = WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ;
	for (int i = 0; i < 4; i++) {
		bool hdr = i % 2 == 0;
		set_tint(&tinted, cases[0].tint);
		struct wlr_output_state state;
		wlr_output_state_init(&state);
		if (hdr) {
			wlr_output_state_set_image_description(&state, &(struct wlr_output_image_description){
				.primaries = WLR_COLOR_NAMED_PRIMARIES_BT2020,
				.transfer_function = WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ,
			});
		}
		// The switch alone has to move the table, whether it changed or not
		tinted.scene_output->gamma_lut_changed = i < 1;
		ok &= wlr_scene_output_build_state(tinted.scene_output, &state,
			&(struct wlr_scene_output_state_options){ .swapchain = tinted.swapchain });
		bool staged = state.committed & WLR_OUTPUT_STATE_COLOR_TRANSFORM;
		if (!staged || (state.color_transform != NULL) == hdr) {
			fprintf(stderr, "FAIL tint, step %d: table %s in %s\n", i, !staged ? "not touched" :
				state.color_transform != NULL ? "on the hardware" : "off the hardware",
				hdr ? "HDR" : "SDR");
			ok = false;
		}
		wlr_output_state_finish(&state);
	}
	tinted.output->impl = headless;
	tinted.output->enabled = false;
	screen_finish(&plain);
	screen_finish(&tinted);
	return ok;
}

int main(void) {
	struct fixture f;
	if (!fixture_init(&f)) {
		fprintf(stderr, "no usable render node\n");
		return SKIP;
	}
	if (!fx_renderer_supports_hdr(f.renderer)) {
		fprintf(stderr, "no floating-point render target\n");
		fixture_finish(&f);
		return SKIP;
	}
	bool ok = test_sdr_colours(&f);
	ok &= test_pq_window(&f);
	ok &= test_blur_keeps_highlights(&f);
	ok &= test_partial_redraw(&f);
	ok &= test_back_to_sdr(&f);
	ok &= test_capture(&f);
	ok &= test_capture_highlights(&f);
	ok &= test_pointer(&f);
	ok &= test_tint(&f);
	fixture_finish(&f);
	return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
