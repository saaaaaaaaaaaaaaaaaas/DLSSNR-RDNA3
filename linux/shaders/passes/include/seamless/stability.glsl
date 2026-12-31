// Engine motion is backward only. Estimate the inverse at the projected
// sample and test the round trip, rather than negating the current vector.
float motion_reliability(ivec2 p,vec2 v) {
    vec2 q=vec2(p)+v;
    if(!inside(q)) return 0.;
    vec2 inverse=-v;
#ifdef NR_TEMPORAL_PAIR
    if(pc.older_valid!=0u) {
        vec2 last=texelFetch(previous_motion,bounded(ivec2(round(q))),0).xy;
        if(!inside(q+last)) return .5;
        inverse=-last;
    }
#endif
    vec2 guess=q+inverse;
    if(!inside(guess)) return .5;
    vec2 back=vector_at(bounded(ivec2(round(guess))));
    if(!inside(q-back)) return .25;
    float mismatch=length(v-back);
    // A competing surface can map to the same history pixel even at
    // constant velocity. Test the local inverse on either side of the edge.
    for(int i=0;i<4;i++) {
        ivec2 offset=i<2?ivec2(2,0):ivec2(0,2);
        ivec2 n=bounded(p+(i%2==0?offset:-offset));
        vec2 other=vector_at(n);
        if(length(vec2(n)+other-q)<1.) mismatch=max(mismatch,length(other-v));
    }
    return 1.-smoothstep(.5,3.,mismatch);
}

// Only relax chroma rejection for small absolute noise on coherent surfaces.
float shadow_trust(ivec2 p,vec3 c,vec3 previous) {
    float dark=1.-smoothstep(.04,.20,max(luma(c),luma(previous)));
    if(!(dark>0.) || !finite3(previous)) return 0.;
    vec3 delta=abs(c-previous);
    float noise=abs(luma(color_at(p+ivec2(1,0)))-luma(color_at(p-ivec2(1,0))))+
                abs(luma(color_at(p+ivec2(0,1)))-luma(color_at(p-ivec2(0,1))));
    float tolerance=clamp(.006+.25*noise,.006,.025);
    float agreement=1.-smoothstep(.35*tolerance,tolerance,max(delta.r,max(delta.g,delta.b)));
    return dark*agreement*(1.-silhouette(p,vector_at(p)))*fg_strength();
}

vec3 motion_release(vec3 old,vec3 target,vec3 c,float alpha,float motion) {
    // Alpha already represents elapsed time. Split log gain into the
    // achromatic lighting term and two independent chromatic components.
    vec3 delta=target-old;
    float tone=dot(delta,kLuma);
    float remaining=clamp(1.-alpha,0.,1.);
    float lighting=1.-pow(remaining,mix(.65,1.,smoothstep(.04,.23,luma(c))));
    float color=1.-pow(remaining,mix(1.25,1.55,smoothstep(1.,6.,motion)));
    return old+vec3(tone)*lighting+(delta-vec3(tone))*color;
}
