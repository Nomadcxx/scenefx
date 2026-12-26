#include "fixture.h"

#include <wlr/render/color.h>

// Draws a texture of one colour onto an SDR buffer.
static bool draw_on_sdr(struct fixture *f, const int in[static 3],
		enum wlr_color_transfer_function tf, enum wlr_color_named_primaries named,
		int out[static 3]) {
	struct wlr_buffer *target = create_target(f, DRM_FORMAT_ABGR8888);
	struct wlr_texture *texture = solid_texture(f, in);
	struct wlr_render_pass *pass = wlr_renderer_begin_buffer_pass(f->renderer, target, NULL);
	if (target == NULL || texture == NULL || pass == NULL) {
		return false;
	}
	struct wlr_color_primaries primaries;
	if (named != 0) {
		wlr_color_primaries_from_named(&primaries, named);
	}
	wlr_render_pass_add_texture(pass, &(struct wlr_render_texture_options){
		.texture = texture,
		.transfer_function = tf,
		.primaries = named != 0 ? &primaries : NULL,
	});
	bool ok = wlr_render_pass_submit(pass) && read_middle(f, target, DRM_FORMAT_ABGR8888, out);
	wlr_texture_destroy(texture);
	wlr_buffer_drop(target);
	return ok;
}

static bool test_pq_on_sdr(struct fixture *f) {
	// PQ codes for 100, 203 and 1000 cd/m², and what they become when 203 is
	// SDR white and highlights are rolled off.
	const struct { int pq, want; } cases[] = {{0, 0}, {520, 185}, {594, 243}, {769, 254}};
	bool ok = true;
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int out[3];
		ok &= draw_on_sdr(f, (int[]){cases[i].pq, cases[i].pq, cases[i].pq},
			WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ, WLR_COLOR_NAMED_PRIMARIES_BT2020, out) &&
			near("PQ grey on SDR", out, (int[]){cases[i].want, cases[i].want, cases[i].want}, 2);
	}
	return ok;
}

static bool test_sdr_is_untouched(struct fixture *f) {
	const struct { enum wlr_color_transfer_function tf; enum wlr_color_named_primaries primaries; } kinds[] = {
		{0, 0},
		{WLR_COLOR_TRANSFER_FUNCTION_GAMMA22, WLR_COLOR_NAMED_PRIMARIES_SRGB},
	};
	bool ok = true;
	for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
		int out[3];
		// 10-bit codes that are exact in 8 bits: 0, 51 and 204 of 255.
		ok &= draw_on_sdr(f, (int[]){0, 1023 * 51 / 255, 1023 * 204 / 255},
			kinds[i].tf, kinds[i].primaries, out) &&
			near("SDR on SDR", out, (int[]){0, 51, 204}, 0);
	}
	return ok;
}

int main(void) {
	struct fixture f;
	if (!fixture_init(&f)) {
		fprintf(stderr, "no usable render node\n");
		return SKIP;
	}
	bool ok = test_sdr_is_untouched(&f);
	ok &= test_pq_on_sdr(&f);
	fixture_finish(&f);
	return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
