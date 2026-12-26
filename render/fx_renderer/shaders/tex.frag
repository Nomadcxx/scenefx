#version 320 es

#define SOURCE %d
#define EFFECTS %d

#define SOURCE_TEXTURE_RGBA 1
#define SOURCE_TEXTURE_RGBX 2
#define SOURCE_TEXTURE_EXTERNAL 3

#if !defined(SOURCE) || !defined(EFFECTS)
#error "Missing shader preamble"
#endif

#if SOURCE == SOURCE_TEXTURE_EXTERNAL
#extension GL_OES_EGL_image_external_essl3 : require
#endif

precision highp float;

in vec2 v_texcoord;

#if SOURCE == SOURCE_TEXTURE_EXTERNAL
uniform samplerExternalOES tex;
#elif SOURCE == SOURCE_TEXTURE_RGBA || SOURCE == SOURCE_TEXTURE_RGBX
uniform sampler2D tex;
#endif

uniform float alpha;

// Set for a texture whose encoding is not that of the target. Outputs are
// blended in gamma 2.2 with sRGB primaries, extended past 1.0 (SDR white) and
// below 0.0 (outside sRGB) where the target can hold that.
uniform bool convert_color;
uniform bool source_pq; // else gamma 2.2
uniform float source_scale; // of linear light, to the target's unit
uniform mat3 source_matrix; // to the target's primaries
uniform int color_target; // enum fx_color_target
uniform vec3 tint; // of the gamma 2.2 encoding

#if EFFECTS
uniform vec2 size;
uniform vec2 position;
uniform float radius_top_left;
uniform float radius_top_right;
uniform float radius_bottom_left;
uniform float radius_bottom_right;

uniform vec2 clip_size;
uniform vec2 clip_position;
uniform float clip_radius_top_left;
uniform float clip_radius_top_right;
uniform float clip_radius_bottom_left;
uniform float clip_radius_bottom_right;
#endif

uniform bool discard_transparent;

out vec4 fragColor;

vec4 sample_texture() {
#if SOURCE == SOURCE_TEXTURE_RGBA || SOURCE == SOURCE_TEXTURE_EXTERNAL
	return texture(tex, v_texcoord);
#elif SOURCE == SOURCE_TEXTURE_RGBX
	return vec4(texture(tex, v_texcoord).rgb, 1.0);
#endif
}

vec3 pq_to_linear(vec3 color) {
	const float c1 = 0.8359375;
	const float c2 = 18.8515625;
	const float c3 = 18.6875;
	vec3 power = pow(clamp(color, 0.0, 1.0), vec3(1.0 / 78.84375));
	return pow(max(power - c1, 0.0) / (c2 - c3 * power), vec3(1.0 / 0.1593017578125));
}

// Keeps what is below the knee and rolls highlights off towards SDR white. The
// channels are scaled together, which keeps the hue. From Umbriel (MIT).
vec3 roll_off(vec3 color) {
	const float knee = 0.8;
	float peak = max(max(color.r, color.g), color.b);
	if (peak <= knee) {
		return color;
	}
	float excess = peak - knee;
	return color * ((knee + excess / (1.0 + excess / (1.0 - knee))) / peak);
}

vec3 linear_to_pq(vec3 color) {
	const float c1 = 0.8359375;
	const float c2 = 18.8515625;
	const float c3 = 18.6875;
	vec3 power = pow(clamp(color, 0.0, 1.0), vec3(0.1593017578125));
	return pow((c1 + c2 * power) / (1.0 + c3 * power), vec3(78.84375));
}

vec3 signed_pow(vec3 color, float exponent) {
	return sign(color) * pow(abs(color), vec3(exponent));
}

vec4 to_target(vec4 color) {
	if (!convert_color || color.a == 0.0) {
		return color;
	}
	vec3 rgb = color.rgb / color.a;
	rgb = source_pq ? pq_to_linear(rgb) : signed_pow(rgb * tint, 2.2);
	rgb = source_matrix * (rgb * source_scale);
	if (color_target == 2) { // FX_COLOR_TARGET_PQ
		rgb = linear_to_pq(rgb);
	} else {
		if (color_target == 0) { // FX_COLOR_TARGET_SDR
			rgb = max(roll_off(rgb), 0.0);
		}
		rgb = signed_pow(rgb, 1.0 / 2.2);
	}
	return vec4(rgb * color.a, color.a);
}

#if EFFECTS
float corner_alpha(vec2 size, vec2 position, bool is_cutout,
		float radius_tl, float radius_tr, float radius_bl, float radius_br);
#endif

void main() {
#if EFFECTS
	float quad_corner_alpha = corner_alpha(
		size - 0.5,
		position + 0.25,
		false,
		radius_top_left,
		radius_top_right,
		radius_bottom_left,
		radius_bottom_right
	);

	// Clipping
	float clip_corner_alpha = corner_alpha(
		clip_size - 1.0,
		clip_position + 0.5,
		true,
		clip_radius_top_left,
		clip_radius_top_right,
		clip_radius_bottom_left,
		clip_radius_bottom_right
	);

	fragColor = to_target(sample_texture()) * alpha * quad_corner_alpha * clip_corner_alpha;
#else
	fragColor = to_target(sample_texture()) * alpha;
#endif

	if (discard_transparent && fragColor.a == 0.0) {
		discard;
	}
}
