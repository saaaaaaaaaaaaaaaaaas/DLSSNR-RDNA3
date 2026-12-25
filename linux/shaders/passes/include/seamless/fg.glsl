// Fixed-cadence corrections. The learned history transport never reads these fields.
const uint CONTINUITY=1u<<20, TRANSITION=1u<<21, PROTECT=1u<<22, PREDICT=1u<<23;
float fg_strength() { return float((pc.options>>24)&63u)/63.0; }

// Reject uncertain samples at velocity discontinuities. Borrow only the
// low-frequency RGB gain of a geometrically compatible current neighbour.
float silhouette(ivec2 p,vec2 v) {
    if(!inside(vec2(p)+v)) return 1;
    ivec2 stepDir=ivec2(round(v/max(1.0,max(abs(v.x),abs(v.y)))));
    if(all(equal(stepDir,ivec2(0)))) stepDir=ivec2(1,0);
    ivec2 side=ivec2(-stepDir.y,stepDir.x);
    float spread=0;
    for(int i=0;i<4;i++) {
        vec2 n=vector_at(bounded(p+(i<2?stepDir:side)*(i%2==0?1:-1)));
        if(!inside(vec2(p)+n)) return 1;
        spread=max(spread,length(n-v));
    }
    return smoothstep(.4,2.0,spread);
}

vec4 surface_gain(ivec2 p,vec3 c,float z) {
    vec4 avg=vec4(0);
    // The closest few texels can still contain the foreground halo.
    // Prefer several donors beyond it and reject high-variance gains.
    for(int radius=4;radius<=16;radius*=2) {
        for(int i=0;i<8;i++) {
            const ivec2 dirs[8]=ivec2[8](ivec2(-1,0),ivec2(1,0),ivec2(0,-1),ivec2(0,1),
                ivec2(-1,-1),ivec2(1,-1),ivec2(1,1),ivec2(-1,1));
            ivec2 t=bounded(p+dirs[i]*radius);
            vec4 tone=imageLoad(projected_tone,t);
            if(tone.a<.25) continue;
            vec3 base=color_at(t);
            float agreement=depth_weight(z,depth_at(t))*color_weight(c,base);
            float contrast=abs(luma(c)-luma(base))/(luma(c)+.03);
            float variance=imageLoad(projected_target,t).a;
            float w=agreement*tone.a*(1-smoothstep(.08,.45,contrast))*
                    (1-smoothstep(.0005,.008,variance))*4./float(radius);
            avg+=vec4(tone.rgb,1)*w;
        }
        if(avg.a>3.) break;
    }
    return vec4(avg.rgb/max(avg.a,1e-5),smoothstep(.1,2.,avg.a));
}

// h.x and h.y are successive full-pass log luminance targets. Always
// extrapolate from the original target, never from another prediction.
float predict_gain(vec4 h,float change,float confidence,float variance) {
    float trend=h.x-h.y, prior=h.y-h.z;
    // A single change may be noise. Require two consistent slopes and
    // reject reversals before extending the smaller of the two.
    if(prior*trend<=0) return 0;
    float agreement=min(abs(trend),abs(prior))/max(.0001,max(abs(trend),abs(prior)));
    trend=sign(trend)*min(abs(trend),abs(prior))*smoothstep(.35,.85,agreement);
    float trust=smoothstep(.45,.95,confidence)*(1-smoothstep(.04,.22,change))*
                (1-smoothstep(.04,.20,abs(trend)))*(1-smoothstep(.001,.02,variance))*
                (1-clamp(h.a,0,1));
    float phase=float(pc.age)/float(2u+(pc.options>>30));
    return fg_strength()*trust*phase*clamp(trend,-.018,.018);
}
