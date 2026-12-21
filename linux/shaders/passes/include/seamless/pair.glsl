// Two independent previous frames. Never extrapolate a neural output or average
// incompatible surfaces. A fresh, valid t-1 sample wins ties against t-2.
struct Projection { vec4 detail, tone, target, stats; };
Projection gather_history(sampler2D r, sampler2D g, sampler2D low,
                          sampler2D a, sampler2D h, vec2 q, vec3 c, float d) {
    Projection v=Projection(vec4(0),vec4(0),vec4(0),vec4(0));
    if(any(isnan(q))||any(isinf(q))||!inside(q)) return v;
    ivec2 base=ivec2(floor(q));vec2 f=fract(q);
    for(int y=0;y<2;y++) for(int x=0;x<2;x++) {
        ivec2 t=base+ivec2(x,y);
        if(!inside(vec2(t))) continue;
        vec4 guide=texelFetch(g,t,0),e=texelFetch(r,t,0),l=texelFetch(low,t,0);
        vec4 target=texelFetch(a,t,0),stats=texelFetch(h,t,0);
        float w=(x==0?1-f.x:f.x)*(y==0?1-f.y:f.y);
        w*=depth_weight(d,guide.a)*color_weight(c,guide.rgb);
        if(!(w>0)) continue; // zero times NaN is not a rejected sample
        float bias=exposure_floor(c,guide.rgb);
        float change=abs(log2((luma(c)+bias)/(luma(guide.rgb)+bias)));
        float wd=w*clamp(e.a,0,1)*(1-smoothstep(1.0,3.0,change));
        if(wd>0&&finite3(e.rgb)) v.detail+=vec4(e.rgb*exposure_ratio(c,guide.rgb),1)*wd;
        float wt=w*clamp(l.a,0,1);
        if(wt>0&&finite3(l.rgb)&&finite3(target.rgb)&&!any(isnan(stats))&&!any(isinf(stats))) {
            v.tone+=vec4(l.rgb,1)*wt;v.target+=target*wt;v.stats+=stats*wt;
        }
    }
    if(v.detail.a>1e-5) v.detail.rgb/=v.detail.a;else v.detail=vec4(0);
    if(v.tone.a>1e-5) {v.tone.rgb/=v.tone.a;v.target/=v.tone.a;v.stats/=v.tone.a;}
    else {v.tone=vec4(0);v.target=vec4(0);v.stats=vec4(0);}
    return v;
}
vec2 detail_offset(ivec2 p,vec3 c,float d) {
    if(pc.flow_enabled==0u) return vec2(0);
    vec2 q=(vec2(p)+0.5)/float(pc.flow_divisor)-0.5;
    ivec2 base=ivec2(floor(q)),sz=textureSize(lite_flow,0);vec2 f=fract(q),sum=vec2(0);float ws=0;
    for(int y=0;y<2;y++) for(int x=0;x<2;x++) {
        ivec2 t=clamp(base+ivec2(x,y),ivec2(0),sz-1);
        vec4 flow=texelFetch(lite_flow,t,0);
        ivec2 cell=bounded(t*int(pc.flow_divisor)+ivec2(pc.flow_divisor/2u));
        float w=(x==0?1-f.x:f.x)*(y==0?1-f.y:f.y);
        w*=depth_weight(d,flow.w)*color_weight(c,color_at(cell));
        if(flow.z>0.25&&!any(isnan(flow))&&!any(isinf(flow))) {sum+=flow.xy*w;ws+=w;}
    }
    return ws>0.25?sum/ws:vec2(0);
}
bool older_coordinate(vec2 q,vec3 c,float d,out vec2 oldq) {
    if(!inside(q)) return false;
    // Motion stored alongside t-1 describes t-1 -> t-2. Composing these two
    // fields also handles acceleration; 2 * current motion does not.
    ivec2 t=bounded(ivec2(round(q)));
    vec4 g=texelFetch(previous_guide,t,0);vec2 mv=texelFetch(previous_motion,t,0).xy;
    if(any(isnan(mv))||any(isinf(mv))) return false;
    if(depth_weight(d,g.a)*color_weight(c,g.rgb)<0.25) return false;
    oldq=q+mv;return inside(oldq);
}
void reproject(ivec2 p) {
    if(all(lessThan(p,imageSize(next_motion)))) imageStore(next_motion,p,vec4(vector_at(p),0,0));
    if(pc.valid==0u) {empty_projection(p);return;}
    vec3 c=color_at(p);float d=depth_at(p);vec2 q=vec2(p)+vector_at(p);
    if(any(isnan(q))||any(isinf(q))||!inside(q)) {empty_projection(p);return;}
    Projection latest=gather_history(previous_residual,previous_guide,previous_tone,
                                     previous_target,previous_statistics,q,c,d);
    vec2 fineq=q+detail_offset(p,c,d);
    if(pc.flow_enabled!=0u&&any(notEqual(fineq,q))) {
        Projection refined=gather_history(previous_residual,previous_guide,previous_tone,
                                          previous_target,previous_statistics,fineq,c,d);
        // Flow must not trade surface confidence for a nominally sharper sample.
        bool accept=refined.detail.a>=latest.detail.a*0.9;
        if(enabled(REFINE)) accept=accept&&motion_cost(p,c,d,fineq-vec2(p))<=motion_cost(p,c,d,q-vec2(p))+.05;
        if(accept) latest.detail=refined.detail;
        else fineq=q;
    }
    latest.detail=cubic_detail(fineq,c,d,latest.detail);
    if(pc.older_valid!=0u && enabled(BLEND_HISTORIES)) {
        vec2 q2;
        bool valid=older_coordinate(q,c,d,q2);
        Projection older;
        if(valid) {
            older=gather_history(older_residual,older_guide,older_tone,older_target,older_statistics,q2,c,d);
            // Strong disagreement can indicate moving lighting on static geometry.
            float a=latest.tone.a,b=older.tone.a*0.8;
            float agree=1-smoothstep(0.08,0.4,length(latest.target.rgb-older.target.rgb));
            float w=b/(b+2*a+1e-5)*mix(1.0,agree,smoothstep(0.0,0.25,a));
            if(b>0.05) {
                latest.tone.rgb=mix(latest.tone.rgb,older.tone.rgb,w);
                latest.target=mix(latest.target,older.target,w);
                if(a<0.05) latest.stats=older.stats;
                latest.tone.a=max(a,b*w);
            }
        }
        if(any(notEqual(fineq,q))) {
            valid=older_coordinate(fineq,c,d,q2);
            if(valid) older=gather_history(older_residual,older_guide,older_tone,older_target,older_statistics,q2,c,d);
        }
        if(valid) {
            float a=latest.detail.a,b=older.detail.a*0.85;
            float delta=length(latest.detail.rgb-older.detail.rgb)/(luma(c)+0.025);
            float agree=1-smoothstep(0.1,0.5,delta);
            float w=b/(b+2*a+1e-5)*mix(1.0,agree,smoothstep(0.0,0.35,a));
            latest.detail.rgb=mix(latest.detail.rgb,older.detail.rgb,w);
            latest.detail.a=max(a,b*w);
        }
    } else if(pc.older_valid!=0u) {
        vec2 q2;
        if(latest.detail.a<0.6&&older_coordinate(fineq,c,d,q2)) {
            Projection older=gather_history(older_residual,older_guide,older_tone,older_target,older_statistics,q2,c,d);
            older.detail.a*=0.85;
            if(latest.detail.a<0.6&&older.detail.a>max(0.35,latest.detail.a+0.15)) latest.detail=older.detail;
        }
        // Lighting always follows engine motion, including the older fallback.
        if(latest.tone.a<0.05&&older_coordinate(q,c,d,q2)) {
            Projection older=gather_history(older_residual,older_guide,older_tone,older_target,older_statistics,q2,c,d);
            if(older.tone.a>0.6) {latest.tone=older.tone;latest.tone.a*=0.8;latest.target=older.target;latest.stats=older.stats;}
        }
    }
    imageStore(projected,p,latest.detail);imageStore(projected_tone,p,latest.tone);
    imageStore(projected_target,p,latest.target);imageStore(projected_statistics,p,latest.stats);
}
