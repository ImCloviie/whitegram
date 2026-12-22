#version 450

layout(location = 0) in vec2 position;
layout(location = 1) in vec2 localIn;
layout(location = 2) in vec4 shapeIn;
layout(location = 3) in vec4 lookIn;
layout(location = 4) in vec4 tintIn;
layout(location = 5) in vec4 moreIn;

layout(location = 0) out vec2 v_place;
layout(location = 1) out vec2 v_local;
layout(location = 2) out vec4 v_shape;
layout(location = 3) out vec4 v_look;
layout(location = 4) out vec4 v_tint;
layout(location = 5) out vec4 v_more;

layout(std140, binding = 0) uniform Params {
	vec2 viewport;
	float flipY;
	float flipTexture;
	vec4 blur;
};

void main() {
	v_place = position;
	v_local = localIn;
	v_shape = shapeIn;
	v_look = lookIn;
	v_tint = tintIn;
	v_more = moreIn;
	vec2 ndc = vec2(-1.0, 1.0) + vec2(2.0, -2.0) * position / viewport;
	gl_Position = vec4(ndc.x, ndc.y * flipY, 0.0, 1.0);
}
