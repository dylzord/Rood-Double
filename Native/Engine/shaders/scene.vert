#version 450
#extension GL_GOOGLE_include_directive:require
#include "scene.glsl"
layout(location=0) out vec3 world;
layout(location=1) out vec3 normal;
layout(location=2) out vec2 uv;
layout(location=3) noperspective out vec2 affine_uv;
layout(location=4) out vec3 color;
layout(location=5) flat out uvec4 mat;
layout(location=6) out float view_z;
layout(location=7) out vec3 previous;
void main() {
    Triangle t=triangles[gl_VertexIndex/3];
    Vertex v=t.v[gl_VertexIndex%3];
    float z=max(v.position.w,1.01);
    vec2 p=v.screen_uv.xy*float(pc.size.z)+vec2(pc.size.w,0);
    vec2 ndc=p/vec2(pc.size.xy)*2-1;
    gl_Position=vec4(ndc*z,z-1,z);
    world=v.position.xyz;
    normal=normalize(cross(t.v[1].position.xyz-t.v[0].position.xyz,t.v[2].position.xyz-t.v[0].position.xyz));
    uv=affine_uv=v.screen_uv.zw;
    color=v.color.rgb; mat=t.material; view_z=z;
    previous=v.previous.w>0.5?v.previous.xyz:v.position.xyz;
}
