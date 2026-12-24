#version 450
layout(set=0,binding=1) uniform sampler2D albedo_map;
layout(set=0,binding=2) uniform sampler2D normal_map;
layout(set=0,binding=3) uniform sampler2D ao_map;
layout(push_constant) uniform Scene { mat4 camera; vec4 flags; vec4 eye; vec4 tint; vec4 control; } scene;
layout(location=0) in vec2 uv;
layout(location=1) in vec3 world;
layout(location=2) in vec3 normal;
layout(location=3) in vec4 tangent;
layout(location=4) in float arm;
layout(set=0,binding=4) uniform sampler2D waves;
layout(set=0,binding=5) uniform sampler2D cracks;
layout(set=0,binding=6) uniform sampler2D surface_map;
layout(location=0) out vec4 color;
void main(){
 const int bayer[16]=int[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
 ivec2 pixel=ivec2(gl_FragCoord.xy/2.)&3;
 if(scene.control.y<1. && scene.control.y<=(float(bayer[pixel.y*4+pixel.x])+.5)/16.)discard;
 vec4 albedo=texture(albedo_map,uv);if(scene.flags.x<0)albedo.a=1;
 if(albedo.a<(scene.flags.x>.5?.39:.004))discard;
 vec3 n=dot(normal,normal)>.01?normalize(normal):normalize(cross(dFdx(world),dFdy(world)));
 vec3 t=tangent.xyz;
 if(dot(t,t)<.01){vec2 u=dFdx(uv),w=dFdy(uv);t=dFdx(world)*w.y-dFdy(world)*u.y;}
 t-=n*dot(n,t);if(dot(t,t)<.00001)t=cross(abs(n.z)<.9?vec3(0,0,1):vec3(0,1,0),n);
 t=normalize(t);vec3 b=cross(n,t)*tangent.w;
 if(scene.flags.z<0){
  vec2 encoded=texture(normal_map,uv).rg;
  vec2 xy=encoded*2-1;
  vec3 detail=scene.control.z>.5
   ? normalize(vec3(encoded.x+encoded.y-1., encoded.y-encoded.x,
                    1.-abs(encoded.x+encoded.y-1.)-abs(encoded.x-encoded.y)))
   : vec3(xy,sqrt(clamp(1-dot(xy,xy),0,1)));
  n=normalize(t*detail.x+b*detail.y+n*detail.z);
 }
 if(scene.eye.w>.5&&arm<.25)discard;
 vec3 view=normalize(scene.eye.xyz-world),light_dir=normalize(vec3(.55,-.35,.8));
 float diffuse=clamp(dot(n,light_dir),0,1),ao=1.;
 if(scene.flags.z<0)ao=texture(ao_map,uv).r;
 float light=scene.flags.y>.5?1:.58+.7*diffuse+.18*clamp(-n.y,0,1);
 vec2 surface=vec2(.5,0.);
 if(scene.flags.z<0 && scene.control.w>.5)surface=texture(surface_map,uv).rg;
 float rough=clamp(surface.r,.08,1.);
 float metalness=surface.g;
 float spec=pow(clamp(dot(reflect(-light_dir,n),view),0,1),mix(128.,4.,rough))*.12;
 vec3 reflected=reflect(-view,n);
 float sky=smoothstep(-.35,.7,reflected.z);
 vec3 environment=mix(vec3(.10,.12,.16),vec3(.62,.68,.78),sky);
 float fresnel=pow(1-clamp(dot(n,view),0,1),5);
 vec3 albedo_linear=pow(max(albedo.rgb,vec3(0)),vec3(2.2));
 vec3 lit=albedo_linear*light*mix(.55,1,ao)*(1.-metalness*.55)
  +mix(vec3(.04),albedo_linear,metalness)*(spec*5.+environment*(.25+.75*fresnel)*(1.-rough*.5));
 float rim=clamp(1-abs(dot(n,view)),0,1);int mode=int(scene.flags.z);float time=scene.flags.w;
 vec4 glow=vec4(0),c=scene.tint;
 if(mode<0)c=vec4(pow(clamp(lit,0,1),vec3(1/2.2)),albedo.a*scene.tint.a);
 else{
  if(mode==11)mode=0;else if(mode==12)mode=2;else if(mode==17)mode=8;else if(mode==18)mode=9;else if(mode>=13)mode-=10;
  if(mode==0){float mask=texture(waves,uv+vec2(.05,.03)*time).r;c.rgb*=.3+mask*4.5;c.a*=.8;}
 else if(mode==1){
  float shine=pow(max(dot(reflected,light_dir),0.),24.);
  // The game's metallic override uses white color/metalness textures and
  // disables AO masking; the underlying model texture must not tint it.
  vec3 metal=vec3(.16+.34*diffuse)+environment*(.42+.58*fresnel)+vec3(shine*.7);
  c.rgb*=pow(clamp(metal,0,1),vec3(1/2.2));
 }
  else if(mode==2)c.rgb*=.45+.55*diffuse;
  else if(mode==4)c.rgb*=8;
  else if(mode==5){float f=pow(rim,.75);c.rgb*=2.25*f;c.a*=.45*f;}
  else if(mode==6){float f=pow(rim,1.5);c.rgb*=20*f;c.a*=.6*f;}
  else if(mode==7){float mask=texture(cracks,uv*2+vec2(.03,.02)*time).r;c.rgb*=mask*3.;c.a*=.8;}
  else if(mode==8){float mask=texture(waves,uv*2.75+vec2(.24,.17)*time).r;float f=mix(.32,1,pow(rim,1.25));c.rgb*=14*f*mask;c.a*=.85*f;}
  else if(mode==9){float mask=texture(waves,uv*vec2(.75,9)+vec2(0,.35)*time).r;c.rgb*=.55+mask*9;c.a*=.6;}
  else if(mode==10)c.rgb=mix(c.rgb,c.brg,pow(rim,2))*(.5+.5*diffuse)+spec*4;
  if(mode==4)glow=scene.tint;else if(mode==6)glow=vec4(scene.tint.rgb,scene.tint.a*pow(rim,1.5)*.6);
 }
 color=scene.control.x>.5?glow:c;
}
