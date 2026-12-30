#include "screen.h"

static bool pixel_at(struct screen *s, struct wlr_buffer *buffer, int x, int y, int rgb[static 3]) {
	struct wlr_texture *texture = wlr_texture_from_buffer(s->f->renderer, buffer);
	uint32_t pixel = 0;
	bool ok = texture != NULL && wlr_texture_read_pixels(texture,
		&(struct wlr_texture_read_pixels_options){
			.data = &pixel, .format = READ, .stride = 4,
			.src_box = { .x = x, .y = y, .width = 1, .height = 1 },
		});
	for (int i = 0; i < 3; i++) {
		rgb[i] = pixel >> (10 * i) & 1023;
	}
	wlr_texture_destroy(texture);
	return ok;
}

// A black shadow on white is light in the corners it rounds and dark in the others.
static bool corners_are(struct screen *s, const char *what, const bool rounded[static 4]) {
	static const int at[4][2] = { {5, 5}, {58, 5}, {58, 58}, {5, 58} };
	struct wlr_buffer *buffer = screen_draw(s, false);
	bool ok = buffer != NULL;
	for (int i = 0; ok && i < 4; i++) {
		int rgb[3] = { 0 };
		if (!pixel_at(s, buffer, at[i][0], at[i][1], rgb) || (rgb[0] > 700) != rounded[i] ||
				(rgb[0] < 300) == rounded[i]) {
			fprintf(stderr, "FAIL %s: corner %d is %d\n", what, i, rgb[0]);
			ok = false;
		}
	}
	wlr_buffer_unlock(buffer);
	return ok;
}

static bool test_shadow_corners(struct fixture *f) {
	struct screen s;
	if (!screen_init(&s, f)) {
		return false;
	}
	wlr_scene_rect_create(&s.scene->tree, SIZE, SIZE, (float[4]){ 1, 1, 1, 1 });
	struct wlr_scene_shadow *shadow = wlr_scene_shadow_create(&s.scene->tree,
		SIZE, SIZE, 0, 2, (float[4]){ 0, 0, 0, 1 });
	bool ok = corners_are(&s, "square", (bool[4]){ false, false, false, false });
	wlr_scene_shadow_set_corner_radius(shadow, 24);
	ok = corners_are(&s, "one radius", (bool[4]){ true, true, true, true }) && ok;
	for (int i = 0; i < 4; i++) {
		int r[4] = { 0 };
		bool rounded[4] = { false };
		r[i] = 24;
		rounded[i] = true;
		wlr_scene_shadow_set_corner_radii(shadow, corner_radii_new(r[0], r[1], r[2], r[3]));
		ok = corners_are(&s, "one corner", rounded) && ok;
	}
	screen_finish(&s);
	return ok;
}

// Of two blurs side by side only the one with its own saturation turns grey.
static bool test_blur_effects(struct fixture *f, bool cached) {
	struct screen s;
	if (!screen_init(&s, f)) {
		return false;
	}
	const int colour[3] = { 818, 205, 102 };
	wlr_scene_set_blur_data(s.scene, 1, 1, 0, 1, 1, 1);
	wlr_scene_rect_create(&s.scene->tree, SIZE, SIZE, (float[4]){ 0.8f, 0.2f, 0.1f, 1 });
	if (cached) {
		wlr_scene_optimized_blur_mark_dirty(
			wlr_scene_optimized_blur_create(&s.scene->tree, SIZE, SIZE));
	}
	struct wlr_scene_blur *blurs[2];
	for (int i = 0; i < 2; i++) {
		blurs[i] = wlr_scene_blur_create(&s.scene->tree, SIZE / 2, SIZE);
		wlr_scene_node_set_position(&blurs[i]->node, i * SIZE / 2, 0);
		wlr_scene_blur_set_should_only_blur_bottom_layer(blurs[i], cached);
	}
	bool ok = true;
	for (int step = 0; step < 3; step++) {
		// The scene's own again at the end.
		wlr_scene_blur_set_effects(blurs[0], -1, step == 1 ? 0 : -1);
		struct wlr_buffer *buffer = screen_draw(&s, false);
		int left[3] = { 0 }, right[3] = { 0 };
		if (buffer == NULL || !pixel_at(&s, buffer, SIZE / 4, SIZE / 2, left) ||
				!pixel_at(&s, buffer, SIZE * 3 / 4, SIZE / 2, right)) {
			fprintf(stderr, "FAIL blur: no frame\n");
			ok = false;
		} else {
			ok = near(cached ? "cached, other blur" : "other blur", right, colour, 4) && ok;
			if (step == 1) {
				ok = near(cached ? "cached, grey blur" : "grey blur", left, (int[3]){ left[1], left[1], left[1] }, 4) && ok;
			} else {
				ok = near(cached ? "cached, plain blur" : "plain blur", left, colour, 4) && ok;
			}
		}
		wlr_buffer_unlock(buffer);
	}
	// Noise moves pixels off the flat colour.
	wlr_scene_blur_set_effects(blurs[0], 0.5f, -1);
	struct wlr_buffer *buffer = screen_draw(&s, false);
	int moved = 0;
	for (int x = 4; buffer != NULL && x < 28; x++) {
		int rgb[3] = { 0 };
		moved += pixel_at(&s, buffer, x, SIZE / 2, rgb) && abs(rgb[0] - colour[0]) > 8;
	}
	wlr_buffer_unlock(buffer);
	if (moved < 6) {
		fprintf(stderr, "FAIL noise%s: %d of 24 pixels moved\n", cached ? ", cached" : "", moved);
		ok = false;
	}
	screen_finish(&s);
	return ok;
}

static struct wlr_buffer *filled(struct fixture *f, uint32_t format, struct wlr_render_color color) {
	struct wlr_buffer *buffer = create_target(f, format);
	struct wlr_render_pass *pass = buffer == NULL ? NULL :
		wlr_renderer_begin_buffer_pass(f->renderer, buffer, NULL);
	if (pass == NULL) {
		return NULL;
	}
	wlr_render_pass_add_rect(pass, &(struct wlr_render_rect_options){
		.box = { .width = SIZE, .height = SIZE },
		.color = color,
		.blend_mode = WLR_RENDER_BLEND_MODE_NONE,
	});
	return wlr_render_pass_submit(pass) ? buffer : NULL;
}

// A window whose next buffer has alpha shows what is behind it.
static bool test_buffer_gains_alpha(struct fixture *f) {
	struct screen s;
	if (!screen_init(&s, f)) {
		return false;
	}
	struct wlr_buffer *opaque = filled(f, DRM_FORMAT_XRGB8888, (struct wlr_render_color){ .a = 1 });
	struct wlr_buffer *clear = filled(f, DRM_FORMAT_ARGB8888, (struct wlr_render_color){ 0 });
	if (opaque == NULL || clear == NULL) {
		fprintf(stderr, "FAIL alpha: no buffer\n");
		return false;
	}
	wlr_scene_rect_create(&s.scene->tree, SIZE, SIZE, (float[4]){ 0.8f, 0.2f, 0.1f, 1 });
	struct wlr_scene_buffer *window = wlr_scene_buffer_create(&s.scene->tree, opaque);
	bool ok = screen_shows(&s, false, "opaque window", (int[3]){ 0, 0, 0 });
	wlr_scene_buffer_set_buffer(window, clear);
	ok = screen_shows(&s, false, "window that gained alpha", (int[3]){ 818, 205, 102 }) && ok;
	wlr_scene_buffer_set_buffer(window, opaque);
	ok = screen_shows(&s, false, "window that lost it", (int[3]){ 0, 0, 0 }) && ok;
	screen_finish(&s);
	wlr_buffer_drop(opaque);
	wlr_buffer_drop(clear);
	return ok;
}

int main(void) {
	struct fixture f;
	if (!fixture_init(&f)) {
		fprintf(stderr, "no usable GPU\n");
		return SKIP;
	}
	bool ok = test_shadow_corners(&f);
	ok = test_blur_effects(&f, false) && ok;
	ok = test_blur_effects(&f, true) && ok;
	ok = test_buffer_gains_alpha(&f) && ok;
	fixture_finish(&f);
	return ok ? 0 : 1;
}
