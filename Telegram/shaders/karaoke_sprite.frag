#version 450

layout(location = 0) in vec2 v_point;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 fragColor;

layout(binding = 1) uniform sampler2D s_texture;

void main() {
	fragColor = texture(s_texture, v_point) * v_color;
}
