// Candidate vectors are borrowed only from compatible current surfaces.
// Penalize inconsistent motion without treating acceleration as a cut.
float motion_cost(ivec2 p,vec3 c,float z,vec2 mv) {
    vec2 q=vec2(p)+mv;
    if(!inside(q)) return 10;
    ivec2 t=bounded(ivec2(round(q)));
    vec4 g=texelFetch(previous_guide,t,0);
    if(!finite3(g.rgb)) return 10;
    float cost=1-depth_weight(z,g.a)*color_weight(c,g.rgb);
    cost+=min(abs(luma(c)-luma(g.rgb))/(luma(c)+0.04),1.0);
#ifdef NR_TEMPORAL_PAIR
    if(pc.older_valid!=0u) {
        vec2 old=texelFetch(previous_motion,t,0).xy;
        if(inside(q+old)) {
            vec4 g2=texelFetch(older_guide,bounded(ivec2(round(q+old))),0);
            cost+=0.12*(1-depth_weight(z,g2.a)*color_weight(c,g2.rgb));
            cost+=0.06*smoothstep(1,6,length(mv-old));
        } else cost+=0.15;
    }
#endif
    return cost;
}
void refine_motion(ivec2 p) {
    vec2 best=engine_vector(p);
    vec3 c=color_at(p);
    float z=depth_at(p);
    if(pc.valid!=0u) {
        float score=motion_cost(p,c,z,best);
        if(score>0.12) {
            for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
                if(x==0&&y==0) continue;
                ivec2 n=bounded(p+ivec2(x,y));
                float match=depth_weight(z,depth_at(n))*color_weight(c,color_at(n));
                if(match<0.6) continue;
                vec2 mv=engine_vector(n);
                float candidate=motion_cost(p,c,z,mv)+0.08+0.25*(1-match);
                if(candidate<score) {score=candidate;best=mv;}
            }
        }
    }
    imageStore(refined_motion,p,vec4(best,0,0));
}
vec2 vector_at(ivec2 p) {
    if(enabled(REFINE)) return imageLoad(refined_motion,p).xy;
    return engine_vector(p);
}

vec4 cubic_weights(float f) {
    float f2=f*f,f3=f*f2;
    return vec4(-0.5*f+f2-0.5*f3,1-2.5*f2+1.5*f3,
                0.5*f+2*f2-1.5*f3,0.5*(f3-f2));
}
// Negative lobes may not cross an occlusion. Retain the validated bilinear
// sample wherever the wider footprint cannot establish surface identity.
vec4 cubic_detail(vec2 q,vec3 c,float z,vec4 bilinear) {
    if(pc.age==0u||!enabled(DETAIL)||bilinear.a<0.85||!inside(q)) return bilinear;
    // Correct the axis with the greatest bilinear attenuation. Fade the
    // one-row correction out when the orthogonal coordinate straddles rows.
    vec2 f=fract(q),phase=min(f,1.-f);
    bool horizontal=phase.x>=phase.y;
    float crossPhase=min(phase.x,phase.y);
    if(max(phase.x,phase.y)<.04 || crossPhase>=.375) return bilinear;
    float u=horizontal?f.x:f.y;
    ivec2 axis=horizontal?ivec2(1,0):ivec2(0,1);
    ivec2 base=ivec2(round(q));
    if(horizontal) base.x=int(floor(q.x)); else base.y=int(floor(q.y));
    vec4 weights=cubic_weights(u);
    vec3 sum=vec3(0),left=vec3(0),right=vec3(0);
    float lum=luma(c);
    for(int i=0;i<4;i++) {
        ivec2 t=bounded(base+axis*(i-1));
        vec4 g=texelFetch(previous_guide,t,0),r=texelFetch(previous_residual,t,0);
        float old=luma(g.rgb);
        if(abs(lum-old)>.35*(max(lum,old)+.01) ||
           !(r.a*depth_weight(z,g.a)*color_weight(c,g.rgb)>.55)||!finite3(r.rgb)) return bilinear;
        vec3 edit=r.rgb*exposure_ratio(c,g.rgb);
        sum+=weights[i]*edit;
        if(i==1) left=edit;
        if(i==2) right=edit;
    }
    vec3 correction=(sum-mix(left,right,u))*(1.-smoothstep(0.,.375,crossPhase));
    vec3 lo=min(bilinear.rgb,min(left,right)),hi=max(bilinear.rgb,max(left,right));
    return vec4(clamp(bilinear.rgb+correction,lo,hi),bilinear.a);
}
vec3 ycocg(vec3 v) { return vec3(dot(v,vec3(.25,.5,.25)),.5*(v.r-v.b),.5*v.g-.25*(v.r+v.b)); }
vec3 rgb_from_ycocg(vec3 v) { return vec3(v.x+v.y-v.z,v.x+v.z,v.x-v.y-v.z); }

// Subtract the local exposure change before classifying a transient.
float reactive_weight(ivec2 p,vec3 c) {
    vec2 q=vec2(p)+vector_at(p);
    if(!inside(q)) return 0;
    ivec2 t=bounded(ivec2(round(q)));
    vec4 g=texelFetch(previous_guide,t,0);
    if(!finite3(g.rgb)) return 0;
    float center=log2((luma(c)+0.01)/(luma(g.rgb)+0.01));
    float surround=0,ws=0;
    const ivec2 dirs[4]=ivec2[4](ivec2(1,0),ivec2(-1,0),ivec2(0,1),ivec2(0,-1));
    for(int i=0;i<4;i++) {
        ivec2 n=bounded(p+dirs[i]);
        vec4 old=texelFetch(previous_guide,bounded(t+dirs[i]),0);
        if(!finite3(old.rgb)) continue;
        float w=depth_weight(g.a,old.a)*depth_weight(depth_at(p),depth_at(n));
        surround+=w*log2((luma(color_at(n))+0.01)/(luma(old.rgb)+0.01));ws+=w;
    }
    float local=abs(center-(ws>0.1?surround/ws:0));
    vec2 chroma=ycocg(c).yz/(luma(c)+0.04)-ycocg(g.rgb).yz/(luma(g.rgb)+0.04);
    return 1-smoothstep(0.13,0.65,max(local,length(chroma)*2));
}

// Clip the signed edit, not the model output. Exclude the center from
// its own bounds so a single colored outlier cannot widen the interval.
vec3 clip_edit(ivec2 p,vec3 c,vec3 edit) {
    vec3 mean=vec3(0),second=vec3(0);
    float ws=0,z=depth_at(p);
    for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
        if(x==0&&y==0) continue;
        ivec2 t=bounded(p+ivec2(x,y));
        vec4 r=imageLoad(projected,t);
        float w=r.a*depth_weight(z,depth_at(t))*color_weight(c,color_at(t));
        vec3 v=ycocg(r.rgb);
        mean+=w*v;second+=w*v*v;ws+=w;
    }
    if(ws<1.5) return edit;
    mean/=ws;
    float relax=1-0.35*smoothstep(1,8,length(vector_at(p)));
    vec3 sigma=sqrt(max(second/ws-mean*mean,vec3(0)));
    vec3 radius=relax*(vec3(2.5,1.8,1.8)*sigma+vec3(.024,.012,.012)*(luma(c)+.04));
    return rgb_from_ycocg(clamp(ycocg(edit),mean-radius,mean+radius));
}

// Estimate the local high-pass response of the neural edit. Rebuild only
// display detail, never feed a spatial guess back into trusted history.
vec3 recover_texture(ivec2 p,vec3 c,vec4 detail) {
    bool missing=detail.a<0.6;
    if((missing&&!enabled(RECOVERY))||(!missing&&!enabled(DETAIL))) return vec3(0);
    vec3 sum=vec3(0),sumEdit=vec3(0),product=vec3(0),second=vec3(0);
    float ws=0,z=depth_at(p);
    for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
        ivec2 t=bounded(p+ivec2(x,y));
        vec4 r=imageLoad(projected,t);
        vec3 base=color_at(t);
        float w=depth_weight(z,depth_at(t))*color_weight(c,base)*r.a;
        sum+=w*base;sumEdit+=w*r.rgb;second+=w*base*base;product+=w*base*r.rgb;ws+=w;
    }
    if(ws<2) return vec3(0);
    vec3 mean=sum/ws;
    vec3 var=max(second/ws-mean*mean,vec3(0));
    vec3 slope=(product/ws-mean*(sumEdit/ws))/(var+0.00002);
    vec3 predicted=clamp(slope,-0.4,0.6)*(c-mean);
    vec3 correction=missing?predicted*(1-smoothstep(.1,.6,detail.a)):
        0.35*(predicted-(detail.rgb-sumEdit/ws))*smoothstep(vec3(0.00002),vec3(0.0003),var);
    vec3 limit=min(sqrt(var)*.35,vec3((luma(c)+.03)*.06));
    return clamp(correction,-limit,limit);
}
