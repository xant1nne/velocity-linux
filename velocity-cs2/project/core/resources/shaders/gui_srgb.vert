#version 450
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aColor;
layout(push_constant) uniform Transform { vec2 scale; vec2 translate; } pc;
out gl_PerVertex { vec4 gl_Position; };
layout(location=0) out struct { vec4 Color; vec2 UV; } Out;
vec3 linear_rgb(vec3 c) {
 return mix(pow((c+0.055)/1.055,vec3(2.4)),c/12.92,lessThanEqual(c,vec3(0.04045)));
}
void main() {
 Out.Color=vec4(linear_rgb(aColor.rgb),aColor.a);
 Out.UV=aUV;
 gl_Position=vec4(aPos*pc.scale+pc.translate,0,1);
}
