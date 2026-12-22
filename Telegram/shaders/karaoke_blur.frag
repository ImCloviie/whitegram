#version 450

layout(location = 0) in vec2 v_point;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Params {
	vec2 viewport;
	float flipY;
	float flipTexture;
	// One texel along the pass, the blur in texels.
	vec4 blur;
};
layout(binding = 1) uniform sampler2D s_texture;

void main() {
	vec2 point = vec2(v_point.x, mix(v_point.y, 1.0 - v_point.y, flipTexture));
	float gap = max(1.0, blur.z / 3.0);
	vec4 sum = texture(s_texture, point);
	float total = 1.0;
	for (int i = 1; i <= 8; ++i) {
		float distance = float(i) * gap;
		float weight = exp(-0.5 * distance * distance / (blur.z * blur.z));
		sum += (texture(s_texture, point + blur.xy * distance)
			+ texture(s_texture, point - blur.xy * distance)) * weight;
		total += 2.0 * weight;
	}
	fragColor = sum / total;
}
