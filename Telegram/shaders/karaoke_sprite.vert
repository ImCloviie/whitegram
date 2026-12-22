#version 450

layout(location = 0) in vec2 position;
layout(location = 1) in vec2 pointIn;
layout(location = 2) in vec4 colorIn;

layout(location = 0) out vec2 v_point;
layout(location = 1) out vec4 v_color;

layout(std140, binding = 0) uniform Params {
	vec2 viewport;
	// -1.0 when the NDC Y axis points down (Vulkan), 1.0 otherwise.
	float flipY;
	// 1.0 when a rendered texture starts from its bottom row (OpenGL).
	float flipTexture;
	vec4 blur;
};

void main() {
	v_point = pointIn;
	v_color = colorIn;
	vec2 ndc = vec2(-1.0, 1.0) + vec2(2.0, -2.0) * position / viewport;
	gl_Position = vec4(ndc.x, ndc.y * flipY, 0.0, 1.0);
}
