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
float nh_luma(vec3 c) { return dot(max(c,vec3(0)),vec3(0.2126,0.7152,0.0722)); }
float nh_depth_at(ivec2 at) {
    ivec2 p=clamp(at,ivec2(0),ivec2(pc.width,pc.height)-1);
    return textureLod(depth,(vec2(p)+0.5)/vec2(pc.width,pc.height),0).r;
}
float nh_depth_weight(float a,float b) {
    if(pc.has_depth==0u || pc.depth_tolerance<=0.0) return 1.0;
    if(isnan(a)||isnan(b)||isinf(a)||isinf(b)) return 0.0;
    float da=pc.reversed_z!=0u?a:1.0-a, db=pc.reversed_z!=0u?b:1.0-b;
    float e=abs(da-db)/max(max(abs(da),abs(db)),0.001);
    return 1.0-smoothstep(pc.depth_tolerance,2.0*pc.depth_tolerance,e);
}
// Allow smooth bidirectional affine depth slopes along camera motion
// (unconditional on PROTECT/age/fg_strength) while rejecting sudden occluders.
float nh_tracking_depth(ivec2 p,vec2 q,float z) {
    if(pc.has_depth==0u || pc.depth_tolerance<=0.0) return z;
    vec2 v=q-vec2(p);
    if(dot(v,v)<4.0) return z;
    ivec2 t=clamp(ivec2(round(q)),ivec2(0),ivec2(pc.width,pc.height)-1);
    float old=texelFetch(previous_guide,t,0).a;
    if(nh_depth_weight(z,old)>=1.0) return z;
    float end=nh_depth_at(t);
    float start=texelFetch(previous_guide,p,0).a;
    if(!(nh_depth_weight(end,old)>0.9 && nh_depth_weight(z,start)>0.9)) return z;
    float a=pc.reversed_z!=0u?z:1.0-z, b=pc.reversed_z!=0u?end:1.0-end;
    float lo=min(a,b), hi=max(a,b);
    if(!(lo>0.0 && lo>hi*0.65)) return z;
    ivec2 m=(p+t)/2;
    float mid=0.5*(nh_depth_at(m)+nh_depth_at(p+t-m));
    float error=abs(mid-0.5*(z+end));
    float trust=1.0-smoothstep(0.25,0.75,error/max(0.00001,pc.depth_tolerance*hi));
    return mix(z,end,trust);
}
float agreement(vec3 c,float d,vec4 old) {
    if(any(isnan(c))||any(isinf(c))||any(isnan(old.rgb))||any(isinf(old.rgb))) return 0.0;
    float dw=nh_depth_weight(d,old.a);
    if(!(dw>0.0)) return 0.0;
    float yc=nh_luma(c), yo=nh_luma(old.rgb);
    vec3 ca=c/max(yc,0.001), cb=old.rgb/max(yo,0.001);
    float chroma=max(max(abs(ca.r-cb.r),abs(ca.g-cb.g)),abs(ca.b-cb.b));
    vec3 diff=abs(c-old.rgb);
    float raw_diff=max(diff.r,max(diff.g,diff.b));
    if((pc.options & 1u)!=0u) {
        float noise=(1.0-smoothstep(0.015,0.07,max(yc,yo)))*
                    (1.0-smoothstep(1.0/255.0,3.0/255.0,raw_diff));
        chroma*=1.0-noise;
    }
    float t=max(pc.color_tolerance,0.001);
    float cw=1.0-smoothstep(t,2.0*t,chroma);
    float bias=(pc.options & (1u<<19))!=0u
        ? mix(0.025,1.0/1024.0,smoothstep(0.06,0.15,max(yc,yo))) : (1.0/1024.0);
    float luma_change=abs(log2((yc+bias)/(yo+bias)));
    float lw=1.0-smoothstep(0.75,1.75,luma_change);
    float small_rgb=1.0-smoothstep(min(0.15*t,0.012),min(0.35*t,0.028),raw_diff);
    return max(cw,small_rgb)*lw*dw;
}
vec4 network_path(ivec2 p,vec2 mv,vec3 c,float d,bool first,uint full) {
    ivec2 size=ivec2(pc.width,pc.height);
    vec2 q=vec2(p)+mv;
    vec4 outValue=vec4(0);
    if(all(greaterThanEqual(q,vec2(0))) && all(lessThanEqual(q,vec2(size-1)))) {
        float tracked=nh_tracking_depth(p,q,d);
        vec2 sum=vec2(0),f=fract(q);
        float confidence=0;
        for(int y=0;y<2;y++) for(int x=0;x<2;x++) {
            vec2 w=mix(1-f,f,vec2(x,y));
            if(!(w.x*w.y>0.)) continue;
            ivec2 a=min(ivec2(q)+ivec2(x,y),size-1);
            vec4 prev=first?vec4(0,0,0,1):imageLoad(path,a);
            float k=w.x*w.y*prev.a*agreement(c,tracked,texelFetch(previous_guide,a,0));
            sum+=k*prev.xy;
            confidence+=k;
        }
        // Reject dead chains; roll off low confidence smoothly instead of a 0.2 cliff.
        vec2 delta=mv+sum/max(confidence,0.0001);
        vec2 src=vec2(p)+delta;
        if(confidence>0.01 && all(greaterThanEqual(src,vec2(0))) && all(lessThanEqual(src,vec2(size-1)))) {
            vec3 rgb=vec3(delta,0);
            float out_conf=min(confidence,1.0);
            if(full!=0u) {
                vec2 extent=vec2(size);
                rgb=(pc.options & 32768u)!=0u
                    ? nr_history_5tap(network_anchor,src+0.5,vec2(0.5),extent-0.5,1.0/extent)
                    : textureLod(network_anchor,(src+0.5)/extent,0).rgb;
                rgb=clamp(rgb,vec3(0.0),vec3(1.0));
                out_conf*=smoothstep(0.01,0.15,confidence);
            }
            if(!any(isnan(rgb)) && !any(isinf(rgb))) outValue=vec4(rgb,out_conf);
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
