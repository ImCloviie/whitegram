#version 450

// Place on the screen and from the centre of the plate, in pixels.
layout(location = 0) in vec2 v_place;
layout(location = 1) in vec2 v_local;
// Half size, corner radius, unit.
layout(location = 2) in vec4 v_shape;
// Darkness, white veil, rim, frost.
layout(location = 3) in vec4 v_look;
layout(location = 4) in vec4 v_tint;
// Opacity, refraction, light from the top, shadow.
layout(location = 5) in vec4 v_more;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Params {
	vec2 viewport;
	float flipY;
	float flipTexture;
	vec4 blur;
};
layout(binding = 1) uniform sampler2D s_blurred;
layout(binding = 2) uniform sampler2D s_scene;

float edgeDistance(vec2 point) {
	vec2 q = abs(point) - v_shape.xy + v_shape.z;
	return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - v_shape.z;
}

vec3 scene(vec2 place, float frost) {
	vec2 point = clamp(place / viewport, vec2(0.0), vec2(1.0));
	point.y = mix(point.y, 1.0 - point.y, flipTexture);
	return mix(texture(s_scene, point).rgb, texture(s_blurred, point).rgb, frost);
}

// Puts a straight colour over a premultiplied one.
vec4 over(vec4 under, vec3 color, float alpha) {
	return under * (1.0 - alpha) + vec4(color * alpha, alpha);
}

void main() {
	float unit = v_shape.w;
	float d = edgeDistance(v_local);
	float inside = clamp(0.5 - d, 0.0, 1.0);

	vec2 q = abs(v_local) - v_shape.xy + v_shape.z;
	vec2 corner = max(q, vec2(0.0));
	vec2 normal = (corner.x + corner.y > 0.001)
		? normalize(corner)
		: ((q.x > q.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
	normal *= vec2(v_local.x < 0.0 ? -1.0 : 1.0, v_local.y < 0.0 ? -1.0 : 1.0);

	// The rim is a round lens: flat inside, steeper to the edge.
	float band = min(26.0 * unit, min(v_shape.x, v_shape.y));
	float t = clamp(1.0 + d / band, 0.0, 1.0);
	float bend = (1.0 - sqrt(max(1.0 - t * t, 0.0))) * v_more.y;
	vec2 pull = normal * bend * 34.0 * unit;
	float frost = v_look.w * (1.0 - 0.45 * bend);
	vec3 seen = vec3(
		scene(v_place + pull, frost).r,
		scene(v_place + pull * 1.1, frost).g,
		scene(v_place + pull * 1.2, frost).b);
	// Frosted glass gathers light: the scene behind it is a bit richer and lighter.
	float grey = dot(seen, vec3(0.299, 0.587, 0.114));
	seen = max(mix(vec3(grey), seen, 1.25), vec3(0.0)) * 1.06;

	float solid = max(v_look.w, bend);
	vec4 color = vec4(min(seen, vec3(1.0)) * solid, solid);
	color = over(color, vec3(0.03), v_look.x);

	float down = clamp(v_local.y / v_shape.y * 0.5 + 0.5, 0.0, 1.0);
	color = over(color, vec3(1.0), clamp(v_look.y + v_more.z * (1.0 - down) * (1.0 - down), 0.0, 1.0));
	color = over(color, vec3(0.0), 0.10 * v_more.z * 4.0 * down * down * down);
	color = over(color, v_tint.rgb, v_tint.a);

	// Light from the top left runs along the rim and comes out at the opposite corner.
	float facing = dot(normal, normalize(vec2(-0.45, -0.9)));
	float lit = 0.30 + 0.70 * pow(max(facing, 0.0), 1.4) + 0.38 * pow(max(-facing, 0.0), 2.5);
	float width = max(1.15 * unit, 1.0);
	float line = clamp(1.0 - abs(d + width * 0.6) / width, 0.0, 1.0);
	float glow = exp(min(d, 0.0) / (5.0 * unit)) * 0.22 * max(facing, 0.0);
	color = over(color, vec3(1.0), clamp((line * lit + glow) * v_look.z, 0.0, 1.0));

	// Eight bits are not enough for slow gradients, a grain of half a step hides the bands.
	float grain = fract(52.9829189 * fract(dot(floor(v_place), vec2(0.06711056, 0.00583715)))) - 0.5;
	color.rgb += grain / 255.0 * color.a;

	color *= inside;
	float under = edgeDistance(v_local - vec2(0.0, 12.0 * unit));
	float shadow = v_more.w * (1.0 - inside) * exp(-max(under, 0.0) / (13.0 * unit));
	// The shadow reaches nothing at the edge of its box.
	shadow *= clamp((46.0 * unit - d) / (16.0 * unit), 0.0, 1.0);
	color.a += shadow * (1.0 - color.a);

	fragColor = color * v_more.x;
}
