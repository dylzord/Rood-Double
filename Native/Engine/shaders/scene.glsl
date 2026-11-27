// Native mesh/material bridge for the rood-boi Vulkan lighting port (CC0).
struct Vertex { vec4 position; vec4 screen_uv; vec4 color; vec4 previous; };
struct Triangle { Vertex v[3]; uvec4 material; };
layout(std430,binding=0) readonly buffer Triangles { Triangle triangles[]; };
layout(std430,binding=1) readonly buffer Vram { uint words[]; };
layout(push_constant) uniform Push { ivec4 size; ivec4 flags; vec4 tuning; } pc;
uint pixel(int x,int y) {
    uint i=uint((y&511)*1024+(x&1023));
    return (words[i/2]>>((i&1)*16))&65535;
}
uint texel(uvec4 mat,vec2 uv) {
    int u=int(floor(uv.x+0.5))&255,v=int(floor(uv.y+0.5))&255;
    int px=int(mat.x&15)*64, py=(mat.x&16)!=0?256:0;
    int depth=int((mat.x>>7)&3), index=0;
    if(depth==0) index=int((pixel(px+u/4,py+v)>>((u&3)*4))&15);
    if(depth==1) index=int((pixel(px+u/2,py+v)>>((u&1)*8))&255);
    return depth>=2?pixel(px+u,py+v):pixel(int(mat.y&63)*16+index,int(mat.y>>6)&511);
}
vec4 material(uvec4 mat,vec2 uv,vec3 color) {
    if((mat.z&1)==0) return vec4(color*(128.0/255.0),1);
    uint t=texel(mat,uv);
    vec3 rgb=vec3(t&31,(t>>5)&31,(t>>10)&31)/31.0;
    return vec4(rgb*((mat.z&2)!=0?vec3(1):color),t==0?0:1);
}
