// Store each half-resolution plane in a separate rectangle. The first four
// planes hold the full reference and three phase errors. The fifth is the
// display correction. Band planes follow only when requested.
ivec2 cell(ivec2 t,int plane) {
    return t+ivec2(plane%2,plane/2)*((ivec2(pc.width,pc.height)+1)/2);
}
int band_start() { return enabled(GLOBAL_PHASE)?5:0; }
vec3 composed(ivec2 t) {
    vec4 d=imageLoad(next_residual,t);
    return lit_color(color_at(t),imageLoad(next_tone,t).rgb)+d.rgb*smoothstep(.1,.9,d.a);
}
float old_cell(ivec2 p,int scale,out ivec2 previous) {
    previous=ivec2(0);
    if(pc.valid==0u) return 0;
    vec2 mv=vector_at(p),q=vec2(p)+mv;
    if(!inside(q)) return 0;
    ivec2 t=bounded(ivec2(round(q)));
    vec4 g=texelFetch(previous_guide,t,0);
    vec3 c=color_at(p);
    if(!finite3(g.rgb)) return 0;
    previous=t/scale;
    float change=abs(log2((luma(c)+.02)/(luma(g.rgb)+.02)));
    return depth_weight(depth_at(p),g.a)*color_weight(c,g.rgb)*
           (1-smoothstep(.1,.42,change))*(1-smoothstep(1,8,length(mv)));
}
// Quarter-resolution base and half-resolution difference from that base.
// Store the observed and filtered bands so the full-resolution residual
// keeps its high frequencies without accumulating two copies of the edit.
// Match the lighting model's shadow floor. A uniform exposure change must
// not look like new low-frequency detail on a reconstructed frame.
float band_scale(vec3 c) { return max(luma(c),enabled(HYBRID_LIGHTING)?.03125:kFloor); }
void update_band(ivec2 tile,int scale) {
    ivec2 p=tile*scale;
    if(!inside(vec2(p))) return;
    int plane=band_start()+(scale==4?0:2);
    ivec2 center=bounded(p+scale/2),old;
    float z=depth_at(center),ws=0;
    vec3 c=color_at(center),avg=vec3(0);
    for(int y=0;y<scale;y++) for(int x=0;x<scale;x++) {
        ivec2 t=bounded(p+ivec2(x,y));
        float w=depth_weight(z,depth_at(t))*color_weight(c,color_at(t))*imageLoad(next_tone,t).a;
        avg+=w*(composed(t)-color_at(t))/band_scale(color_at(t));ws+=w;
    }
    float conf=clamp(ws/float(scale*scale),0,1);
    avg/=max(ws,1e-5);
    if(scale==2) avg-=imageLoad(next_quality,cell(tile/2,band_start())).rgb;
    float trust=old_cell(center,scale,old)*conf;
    vec3 filtered=avg;
    if(trust>0) {
        vec4 carried=imageLoad(previous_quality,cell(old,plane+1));
        float limit=scale==4?.12:.055;
        float same=1-smoothstep(limit,limit*3,length(avg-carried.rgb));
        float response=scale==4?.68:.38;
        filtered=mix(avg,clamp(carried.rgb,avg-limit,avg+limit),trust*carried.a*same*response);
    }
    // Combine the two band corrections at half resolution. The final pass
    // then needs one four-tap upsample instead of two pairs of four-tap reads.
    vec3 display=avg;
    if(scale==2) {
        ivec2 low=tile/2;
        vec4 raw=imageLoad(next_quality,cell(low,band_start()));
        vec4 stable=imageLoad(next_quality,cell(low,band_start()+1));
        ivec2 lowCenter=bounded(low*4+2);
        float weight=raw.a*depth_weight(z,depth_at(lowCenter))*color_weight(c,color_at(lowCenter));
        display=filtered-avg+weight*(stable.rgb-raw.rgb);
    }
    imageStore(next_quality,cell(tile,plane),vec4(display,conf));
    imageStore(next_quality,cell(tile,plane+1),vec4(filtered,conf));
}
vec3 band_delta(ivec2 p) {
    const int scale=2;
    int plane=band_start()+2;
    vec2 q=(vec2(p)+.5)/float(scale)-.5;
    ivec2 base=ivec2(floor(q)),last=(ivec2(pc.width,pc.height)-1)/scale;
    vec2 f=fract(q);
    vec3 sum=vec3(0);
    float z=depth_at(p);
    for(int y=0;y<=1;y++) for(int x=0;x<=1;x++) {
        ivec2 t=clamp(base+ivec2(x,y),ivec2(0),last);
        vec4 a=imageLoad(next_quality,cell(t,plane));
        float w=(x==0?1-f.x:f.x)*(y==0?1-f.y:f.y);
        ivec2 center=bounded(t*scale+scale/2);
        w*=depth_weight(z,depth_at(center))*color_weight(color_at(p),color_at(center));
        sum+=w*a.a*a.rgb;
    }
    return sum*band_scale(color_at(p));
}

// Four independent log ratios in a 2x2 Haar neighborhood. The two axis
// differences measure contrast and the diagonal measures finer detail.
vec4 metrics(vec3 a,vec3 b,vec3 c,vec3 d) {
    vec4 y=vec4(luma(a),luma(b),luma(c),luma(d));
    float chroma=length(ycocg(a).yz)+length(ycocg(b).yz)+length(ycocg(c).yz)+length(ycocg(d).yz);
    return vec4(dot(y,vec4(.25)),chroma*.25,
        length(vec2(y.x-y.y+y.z-y.w,y.x+y.y-y.z-y.w))*.25,abs(y.x-y.y-y.z+y.w)*.25);
}
void track_global(ivec2 tile) {
    ivec2 a=tile*2;
    if(!inside(vec2(a))) return;
    ivec2 b=bounded(a+ivec2(1,0)),c=bounded(a+ivec2(0,1)),d=bounded(a+1),old;
    vec4 src=metrics(color_at(a),color_at(b),color_at(c),color_at(d));
    vec4 dst=metrics(composed(a),composed(b),composed(c),composed(d));
    vec4 value=log2((dst+.01)/(src+.01));
    float trust=old_cell(a,2,old);
    float z=depth_at(a);
    trust*=min(depth_weight(z,depth_at(b)),min(depth_weight(z,depth_at(c)),depth_weight(z,depth_at(d))));
    vec4 reference=vec4(-32),correction=vec4(0);
    if(trust>.55) reference=imageLoad(previous_quality,cell(old,0));
    bool keep=reference.x>-31 && (pc.age!=0u||abs(reference.x-value.x)<.35);
    if(pc.age==0u) reference=value;
    imageStore(next_quality,cell(tile,0),reference);
    for(int i=1;i<=3;i++) {
        vec4 prior=vec4(0);
        if(keep) prior=imageLoad(previous_quality,cell(old,i));
        if(keep && i==int(pc.age)) {
            vec4 error=clamp(reference-value,-.32,.32);
            vec4 same=1-smoothstep(vec4(.025),vec4(.18),abs(error-prior));
            correction=sign(error)*min(abs(error),abs(prior))*step(vec4(.00001),error*prior)*same*trust;
            prior=error;
        }
        imageStore(next_quality,cell(tile,i),prior);
    }
    imageStore(next_quality,cell(tile,4),correction);
}
vec3 apply_global(ivec2 p,vec3 result) {
    vec4 bias=imageLoad(next_quality,cell(p/2,4));
    if(all(equal(bias,vec4(0)))) return result;
    if(enabled(PHASE_CORRECTION)) bias.x*=smoothstep(.04,.16,luma(color_at(p)));
    vec4 gain=exp2(bias*vec4(.65,.45,.4,.32))-1;
    ivec2 t=p/2*2;
    vec4 y=vec4(luma(composed(t)),luma(composed(bounded(t+ivec2(1,0)))),
                luma(composed(bounded(t+ivec2(0,1)))),luma(composed(bounded(t+1))));
    float center=dot(y,vec4(.25));
    float diagonal=(y.x-y.y-y.z+y.w)*(((p.x+p.y)%2==0)?.25:-.25);
    float contrast=luma(composed(p))-center-diagonal;
    vec3 delta=vec3(center*gain.x+contrast*gain.z+diagonal*gain.w)+(result-luma(result))*gain.y;
    float limit=.1*(luma(result)+.02);
    return result+clamp(delta,-limit,limit);
}
