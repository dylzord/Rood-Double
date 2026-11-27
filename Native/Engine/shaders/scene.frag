#version 450
#extension GL_GOOGLE_include_directive:require
#include "scene.glsl"
layout(location=0) in vec3 world;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=3) noperspective in vec2 affine_uv;
layout(location=4) in vec3 color;
layout(location=5) flat in uvec4 mat;
layout(location=6) in float view_z;
layout(location=7) in vec3 previous;
layout(location=0) out vec4 position_out;
layout(location=1) out vec4 normal_out;
layout(location=2) out vec4 albedo_out;
layout(location=3) out float depth_out;
layout(location=4) out vec4 motion_out;
void main() {
    vec4 c=material(mat,pc.flags.x!=0?uv:affine_uv,color);
    if(c.a==0) discard;
    position_out=vec4(world,1);
    normal_out=vec4(gl_FrontFacing?normal:-normal,1);
    albedo_out=vec4(c.rgb,1);
    depth_out=view_z;
    motion_out=vec4(previous-world,0);
}
