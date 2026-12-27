// Fixed-cadence corrections. The learned history transport never reads these fields.
const uint CONTINUITY=1u<<20, TRANSITION=1u<<21, PROTECT=1u<<22, PREDICT=1u<<23;
float fg_strength() { return float((pc.options>>24)&63u)/63.0; }

// A dark pavement joint and a lit stone can have identical chroma and depth.
// Reject individual taps before normalization, including t-2 and hole donors.
// Keep matching shadows, even when the camera moves quickly.
bool reject_shadow(vec3 c,vec3 guide,vec3 gain,vec3 detail) {
    if(!enabled(PROTECT)) return false;
    float y=luma(c), old=luma(guide);
    float gap=abs(y-old);
    float limit=mix(.85,.40,fg_strength());
    return min(y,old)<.10 && gap>limit*(max(y,old)+.008) &&
           (dot(gain,kLuma)<-.35 || dot(detail,kLuma)<-.25*(old+.004));
}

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
            if(reject_shadow(c,base,tone.rgb,vec3(0))) continue;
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

// Sample the lighting correction along the depth contour. Validate the
// endpoints independently so a narrow foreground limb can lie between them.
vec3 follow_background(ivec2 p,vec3 c,float z,vec3 result,float edge) {
    float y=luma(c), sum=0., weight=0.;
    vec2 v=vector_at(p);
    for(int i=0;i<4;i++) {
        ivec2 q=p+ivec2((i%2==0?1:-1)*(i<2?18:36),0);
        if(!inside(vec2(q))) continue;
        vec3 base=color_at(q);
        vec4 tone=imageLoad(next_tone,q);
        float w=depth_weight(z,depth_at(q))*color_weight(c,base)*smoothstep(.05,.6,tone.a);
        w*=1.-smoothstep(.12,.45,abs(luma(base)-y)/(y+.02));
        w*=1.-smoothstep(2.,6.,length(vector_at(q)-v));
        if(!(w>0.)) continue;
        sum+=w*(luma(lit_color(c,tone.rgb))-y);
        weight+=w;
    }
    float local=luma(lit_color(c,imageLoad(next_tone,p).rgb))-y;
    float limit=min(.045,.15*y);
    float lift=clamp(sum/max(weight,.001)-local,-min(.022,.08*y),limit);
    // Fade long projections where nearby samples increasingly diverge.
    edge*=1.-smoothstep(8.,18.,length(v));
    lift*=smoothstep(.001,.009,abs(lift));
    return result+c*(lift/max(y,.01))*edge*smoothstep(.15,1.,weight)*fg_strength();
}

// Bound excess darkening on the background side of a dark silhouette.
// Read only completed tone and residual fields, never neighbouring answers.
vec3 guard_halo(ivec2 p,vec3 c,vec3 result) {
    float y=luma(c), loss=y-luma(result);
    // Forward ground motion points upward in the history buffer.
    bool follow=pc.age!=0u && pc.valid!=0u && vector_at(p).y<-.5 && imageLoad(next_tone,p).a>.05;
    if((!follow && !(loss>.004)) || pc.has_depth==0u || pc.depth_tolerance<=0.) return result;
    float z=depth_at(p);
    float farDepth=pc.reversed_z!=0u?z:1.-z;
    float best=0.;
    ivec2 dir=ivec2(0), foreground=p;
    const ivec2 axes[4]=ivec2[4](ivec2(1,0),ivec2(-1,0),ivec2(0,1),ivec2(0,-1));
    for(int radius=8;radius<=16;radius+=8) for(int i=0;i<4;i++) {
        ivec2 q=bounded(p+axes[i]*radius);
        float nz=depth_at(q);
        float nearDepth=pc.reversed_z!=0u?nz:1.-nz;
        if(!(nearDepth>farDepth)) continue;
        float edge=(1.-depth_weight(z,nz))*smoothstep(.15,.55,(y-luma(color_at(q)))/(y+.01));
        edge*=radius==8?1.:.75;
        if(edge>best) { best=edge; dir=axes[i]; foreground=q; }
    }
    if(best<=0.) return result;
    // Preserve static contact shadows. Relative motion also covers a centred
    // character with a stationary screen position and a scrolling background.
    vec2 relative=vector_at(foreground)-vector_at(p);
    float speed=length(relative);
    if(!(speed>.25) || isinf(speed)) return result;
    best*=smoothstep(.25,1.5,speed);
    // Relative motion is current -> previous. Only the receding edge
    // uncovers background that was hidden at the last full update.
    float retreat=-dot(relative,vec2(dir));
    float trail=pc.age>=2u ? smoothstep(1.,5.,retreat) : 0.;
    int shift=int(round(trail*min(32.,float(pc.age)*max(0.,retreat))));
    float sum=0., weight=0.;
    for(int r=16;r<=32 && loss>.004;r+=16) {
        ivec2 q=p-dir*(r+shift);
        if(!inside(vec2(q))) continue;
        vec3 base=color_at(q);
        float agreement=depth_weight(z,depth_at(q))*color_weight(c,base);
        agreement*=1.-smoothstep(.10,.35,abs(y-luma(base))/(y+.01));
        vec4 tone=imageLoad(next_tone,q);
        vec4 detail=imageLoad(next_residual,q);
        float w=agreement*smoothstep(.1,.7,tone.a);
        vec3 corrected=lit_color(base,tone.rgb)+detail.rgb*smoothstep(.1,.9,detail.a);
        sum+=w*max(0.,luma(base)-luma(corrected))/(luma(base)+.01);
        weight+=w;
    }
    best=mix(best,1.,trail);
    float excess=loss-(y+.01)*sum/max(weight,.001);
    float restore=max(0.,excess-.004)*best*smoothstep(.2,1.,weight)*fg_strength();
    if(loss>.004) result=mix(result,c,clamp(restore/loss,0.,1.));
    if(follow) {
        // A continuous road slope can also produce a large depth difference.
        float end=depth_at(foreground);
        float mid=depth_at((p+foreground)/2);
        float jump=abs(mid-.5*(z+end))/max(abs(end-z),.00001);
        if(jump>.15) result=follow_background(p,c,z,result,smoothstep(.05,.6,best)*smoothstep(.15,.4,jump));
    }
    return result;
}
