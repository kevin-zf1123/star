// All intermediates are straight RGBA8 in document space. Color transforms
// for display happen only in the final painter. Coordinates are full-size.
#ifndef FX_WIDTH
#define FX_WIDTH 16
#endif
layout(local_size_x=FX_WIDTH,local_size_y=8) in;
layout(set=0,binding=0) uniform sampler2D source;
layout(set=0,binding=1) uniform sampler2D backing;
layout(set=0,binding=2) uniform sampler2D coverageMap;
layout(set=1,binding=0,rgba8) writeonly uniform image2D dest;
layout(set=2,binding=0,std140) uniform Parameters {
    ivec4 spec; // page width, page height, pass, opcode
    vec4 p;
    vec4 q;
    vec4 options; // pass strength, output mode, opacity, reserved
    vec4 paper;
    uvec4 lut[64];
} params;
#define sizeXY (params.spec.xy)
#define kind (params.spec.z)
#define op (params.spec.w)
#define P (params.p)
#define Q (params.q)
#define alphaMix (params.options.x)
#define point ivec2(gl_GlobalInvocationID.xy)
#define clipped(at) clamp(at,ivec2(0),sizeXY-1)
const float pi=3.141592653589793;
const float rad=pi/180.0;
vec4 quantize(vec4 v){return floor(clamp(v,0.0,255.0)+.5);}
vec4 sampleAt(ivec2 at){return floor(texelFetch(source,clipped(at),0)*255.0+0.5);}
vec4 original(ivec2 at){return floor(texelFetch(backing,at,0)*255.0+0.5);}
float luma(vec4 t){return floor((dot(t.rgb,vec3(54,183,19))+128.0)/256.0);}
float light(vec4 t){return 255.0-floor((255.0-luma(t))*t.a/255.0);}
float local(ivec2 at){return light(sampleAt(at));}
vec4 premultiply(vec4 t){return vec4(t.rgb*t.a,t.a);}
vec4 straight(vec4 t,float samples){return t.a>0.0?vec4(t.rgb/t.a,t.a/samples):vec4(0);}
uint scramble(uvec2 at,uint seed){
    uint v=at.x*0x1f123bb5u+at.y*0x5f356495u+seed*0x9e3779b9u;
    v=(v^(v>>16))*0x7feb352du;
    v=(v^(v>>15))*0x846ca68bu;
    return v^(v>>16);
}
void storePixel(ivec2 at,vec4 result){
    vec4 v=quantize(result);
    if(alphaMix<1.0)v=quantize(mix(original(at),v,alphaMix));
    int modes=floatBitsToInt(params.options.y);
    if((modes&2)!=0){
        float coverage=texelFetch(coverageMap,at,0).a;
        if((modes&4)!=0)coverage=1.-coverage;
        v=quantize(mix(original(at),v,coverage));
    }
    if((modes&1)!=0){
        float cell=((at.x/16+at.y/16)&1)==0?242.:213.;
        vec3 page=mix(vec3(cell),params.paper.rgb*255.,params.paper.a);
        v=vec4(mix(page,v.rgb,v.a*(params.options.z/255.)),255.);
    }
    imageStore(dest,at,v*(1.0/255.0));
}
