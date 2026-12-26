#ifndef TESTS_FIXTURE_H
#define TESTS_FIXTURE_H

#include <drm_fourcc.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend/headless.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/allocator.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/render/interface.h>
#include <wlr/render/pass.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_output.h>
#include <xf86drm.h>

#include "scenefx/render/fx_renderer/fx_renderer.h"

#define SIZE 64
#define SKIP 77 // meson counts this exit status as a skipped test

struct fixture {
	struct wl_display *display;
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
};

// Renders off screen on the first render node that works, or on
// SCENEFX_TEST_DEVICE.
static inline bool fixture_init(struct fixture *f) {
	*f = (struct fixture){ .display = wl_display_create() };
	f->backend = wlr_headless_backend_create(wl_display_get_event_loop(f->display));
	f->backend->buffer_caps |= WLR_BUFFER_CAP_DMABUF;
	for (int i = 128; i < 136 && f->renderer == NULL; i++) {
		char path[64];
		snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
		const char *wanted = getenv("SCENEFX_TEST_DEVICE");
		int fd = open(wanted != NULL ? wanted : path, O_RDWR | O_CLOEXEC);
		if (fd < 0) {
			continue;
		}
		f->renderer = fx_renderer_create_with_drm_fd(fd);
		if (f->renderer != NULL) {
			f->allocator = wlr_allocator_autocreate(f->backend, f->renderer);
		}
		close(fd);
	}
	return f->renderer != NULL && f->allocator != NULL;
}

static inline void fixture_finish(struct fixture *f) {
	wlr_allocator_destroy(f->allocator);
	wlr_renderer_destroy(f->renderer);
	wlr_backend_destroy(f->backend);
	wl_display_destroy(f->display);
}

static inline struct wlr_buffer *create_target(struct fixture *f, uint32_t format) {
	const struct wlr_drm_format *found = wlr_drm_format_set_get(
		f->renderer->impl->get_render_formats(f->renderer), format);
	return found == NULL ? NULL :
		wlr_allocator_create_buffer(f->allocator, SIZE, SIZE, found);
}

// A texture of one colour, given as 10-bit channels.
static inline struct wlr_texture *solid_texture(struct fixture *f, const int rgb[static 3]) {
	static uint32_t pixels[SIZE * SIZE];
	for (int i = 0; i < SIZE * SIZE; i++) {
		pixels[i] = 3u << 30 | (uint32_t)rgb[2] << 20 | (uint32_t)rgb[1] << 10 | (uint32_t)rgb[0];
	}
	return wlr_texture_from_pixels(f->renderer, DRM_FORMAT_ABGR2101010,
		SIZE * 4, SIZE, SIZE, pixels);
}

// The middle pixel of a buffer, in the units of the format's channels.
static inline bool read_middle(struct fixture *f, struct wlr_buffer *buffer,
		uint32_t format, int rgb[static 3]) {
	struct wlr_texture *texture = wlr_texture_from_buffer(f->renderer, buffer);
	uint32_t pixel = 0;
	bool ok = texture != NULL && wlr_texture_read_pixels(texture,
		&(struct wlr_texture_read_pixels_options){
			.data = &pixel, .format = format, .stride = 4,
			.src_box = { .x = SIZE / 2, .y = SIZE / 2, .width = 1, .height = 1 },
		});
	int bits = format == DRM_FORMAT_ABGR8888 || format == DRM_FORMAT_XBGR8888 ? 8 : 10;
	for (int i = 0; i < 3; i++) {
		rgb[i] = pixel >> (bits * i) & ((1 << bits) - 1);
	}
	wlr_texture_destroy(texture);
	return ok;
}

static inline bool near(const char *what, const int got[static 3],
		const int want[static 3], int tolerance) {
	for (int i = 0; i < 3; i++) {
		if (abs(got[i] - want[i]) > tolerance) {
			fprintf(stderr, "FAIL %s: got %d %d %d, want %d %d %d\n", what,
				got[0], got[1], got[2], want[0], want[1], want[2]);
			return false;
		}
	}
	return true;
}

#endif
