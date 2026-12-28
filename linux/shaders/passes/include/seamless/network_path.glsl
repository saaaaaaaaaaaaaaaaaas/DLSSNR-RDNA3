#include "../../../rdna3/include/temporal_history.glsl"

// Keep the centre guide for rejection. Only the motion lookup moves to
// the closest surface. Both network blocks consume the shared projection.
ivec2 network_motion_pixel(ivec2 p,float centre) {
    if ((pc.options & 65536u)==0u || pc.has_depth==0u) return p;
    ivec2 last=ivec2(pc.width,pc.height)-1, best=p;
    for(int y=-1;y<=1;y+=2) for(int x=-1;x<=1;x+=2) {
        ivec2 at=clamp(p+ivec2(x,y),ivec2(0),last);
        float z=textureLod(depth,(vec2(at)+0.5)/vec2(pc.width,pc.height),0).r;
        if(pc.reversed_z!=0u ? z>centre : z<centre) { centre=z; best=at; }
    }
    return best;
}
float agreement(vec3 c,float d,vec4 old) {
    vec3 diff=abs(c-old.rgb);
    float e=max(diff.r,max(diff.g,diff.b))/max(pc.color_tolerance,0.001);
    if(pc.has_depth!=0u && pc.depth_tolerance>0.0) {
        float a=pc.reversed_z!=0u?d:1-d,b=pc.reversed_z!=0u?old.a:1-old.a;
        e=max(e,abs(a-b)/(max(0.001,max(abs(a),abs(b)))*pc.depth_tolerance));
    }
    return 1-smoothstep(0.5,1.5,e);
}
vec4 network_path(ivec2 p,vec2 mv,vec3 c,float d,bool first,uint full) {
    ivec2 size=ivec2(pc.width,pc.height);
    vec2 q=vec2(p)+mv;
    vec4 outValue=vec4(0);
    if(all(greaterThanEqual(q,vec2(0))) && all(lessThanEqual(q,vec2(size-1)))) {
        vec2 sum=vec2(0),f=fract(q);
        float confidence=0;
        for(int y=0;y<2;y++) for(int x=0;x<2;x++) {
            vec2 w=mix(1-f,f,vec2(x,y));
            if(!(w.x*w.y>0.)) continue;
            ivec2 a=min(ivec2(q)+ivec2(x,y),size-1);
            vec4 prev=first?vec4(0,0,0,1):imageLoad(path,a);
            float k=w.x*w.y*prev.a*agreement(c,d,texelFetch(previous_guide,a,0));
            sum+=k*prev.xy;
            confidence+=k;
        }
        // Reject ambiguous chains instead of averaging unrelated surfaces.
        vec2 delta=mv+sum/max(confidence,0.0001);
        vec2 src=vec2(p)+delta;
        if(confidence>0.2 && all(greaterThanEqual(src,vec2(0))) && all(lessThanEqual(src,vec2(size-1)))) {
            vec3 rgb=vec3(delta,0);
            if(full!=0u) {
                vec2 extent=vec2(size);
                rgb=(pc.options & 32768u)!=0u
                    ? nr_history_5tap(network_anchor,src+0.5,vec2(0.5),extent-0.5,1.0/extent)
                    : textureLod(network_anchor,(src+0.5)/extent,0).rgb;
            }
            if(!any(isnan(rgb)) && !any(isinf(rgb))) outValue=vec4(rgb,min(confidence,1));
        }
    }
#ifdef NR_NETWORK_FAST
    // Match the native RGBA16F history conversion when projecting into a
    // recycled FP32 guide. Keep motion and confidence FP32 on every skip.
    if(full==2u) outValue=vec4(unpackHalf2x16(packHalf2x16(outValue.xy)),
                                 unpackHalf2x16(packHalf2x16(outValue.zw)));
#endif
    return outValue;
}
