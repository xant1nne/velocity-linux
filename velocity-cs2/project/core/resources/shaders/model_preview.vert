#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=2) in uvec4 ids;
layout(location=3) in vec4 weights;
layout(location=4) in vec3 normal;
layout(location=5) in vec4 tangent;
layout(location=6) in float arm;
layout(set=0,binding=0,std430) readonly buffer Bones { mat4 bones[]; } skin;
layout(push_constant) uniform Scene { mat4 camera; vec4 flags; vec4 eye; vec4 tint; vec4 control; } scene;
layout(location=0) out vec2 out_uv;
layout(location=1) out vec3 world;
layout(location=2) out vec3 out_normal;
layout(location=3) out vec4 out_tangent;
layout(location=4) out float out_arm;
void main(){
 vec4 p=vec4(0);vec3 n=vec3(0),t=vec3(0);
 for(int i=0;i<4;i++){
  mat4 m=skin.bones[min(ids[i],959u)];
  p+=(m*vec4(position,1))*weights[i];
  n+=(m*vec4(normal,0)).xyz*weights[i];t+=(m*vec4(tangent.xyz,0)).xyz*weights[i];
 }
 gl_Position=scene.camera*p;gl_Position.y=-gl_Position.y;
 out_arm=arm;out_uv=uv;world=p.xyz;out_normal=n;out_tangent=vec4(t,tangent.w);
}
