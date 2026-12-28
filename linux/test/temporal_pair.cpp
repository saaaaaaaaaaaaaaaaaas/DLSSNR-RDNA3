// Real Vulkan component oracle; no learned model. Production shaders and state.
#define NR_DITTO_FIXTURE_LIBRARY
#include "dittosr_stage.cpp"
#include "nr_seamless.hpp"
#include "nr_runtime.hpp"

struct PairTest : Test {
    nrvk::Context ctx;
    static constexpr unsigned W=129,H=97; // partial flow cells and workgroups
    nrvk::Context::Image shown,answer,motion,depth;
    std::vector<float> src=std::vector<float>(W*H*4),out=src,mv=std::vector<float>(W*H*2),z=std::vector<float>(W*H,.7f);
    PairTest() {
        ctx.instance=host.instance;ctx.physical=host.physical;ctx.device=host.device;
        ctx.queue=host.queue;ctx.family=host.queue_family;ctx.mem=mem;ctx.adopted=true;
        shown=ctx.image(W,H,VK_FORMAT_R32G32B32A32_SFLOAT,true);
        answer=ctx.image(W,H,VK_FORMAT_R32G32B32A32_SFLOAT,false);
        motion=ctx.image(W,H,VK_FORMAT_R32G32_SFLOAT,false);
        depth=ctx.image(W,H,VK_FORMAT_R32_SFLOAT,true);
    }
    ~PairTest(){for(auto* im:{&shown,&answer,&motion,&depth})ctx.destroy(*im);ctx.destroy();}
    void dense_estimate(const char* shaders) {
        constexpr unsigned w=(W+3)/4,h=(H+3)/4;
        auto now=ctx.image(w,h,VK_FORMAT_R32_SFLOAT,false);
        auto prev=ctx.image(w,h,VK_FORMAT_R32_SFLOAT,false);
        std::vector<float> data(w*h),result(W*H*2);
        for(unsigned i=0;i<w*h;++i) data[i]=float((i*71u+i*i*29u)%257u)/257.f;
        ctx.upload(prev,data.data(),data.size()*4);
        std::rotate(data.begin(),data.begin()+1,data.end());
        ctx.upload(now,data.data(),data.size()*4);
        nrvk::Kernel kernel;
        struct Push { unsigned width,height,cw,ch,radius,first,last; float reject; } p{w,h,1,1,1,1,1,.5f};
        kernel.create(ctx,std::string(shaders)+"/motion_estimate.spv",{},sizeof p,{&now,&prev,&motion,&motion});
        auto run=[&] {
            ctx.one_shot([&](VkCommandBuffer cmd){
                vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,kernel.pipeline);
                vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,kernel.layout,0,1,&kernel.set,0,nullptr);
                vkCmdPushConstants(cmd,kernel.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof p,&p);
                vkCmdDispatch(cmd,(w+7)/8,(h+7)/8,1);
            });
            ctx.download(motion,result.data(),result.size()*4);
        };
        run();
        for(unsigned y=16;y<H-16;++y) for(unsigned x=16;x<W-20;++x)
            assert(std::abs(result[2*(y*W+x)]-4.f/W)<1e-6f);
        p.first=2;run();
        for(float v:result) assert(v==0.f);
        kernel.destroy();ctx.destroy(now);ctx.destroy(prev);
    }
    void shared_scratch(const char* shaders) {
        std::weak_ptr<nr::SeamlessHistory::Scratch> pool;
        nr::SeamlessHistory a,b;
        a.create(ctx,shaders,shown,answer,motion,depth,1,false,50,false,0,&pool);
        b.create(ctx,shaders,shown,answer,motion,depth,2,false,50,false,0,&pool);
        assert(a.scratch==b.scratch && a.tone[0].handle!=b.tone[0].handle);
        upload(0,0,true);
        ctx.one_shot([&](VkCommandBuffer cmd) {
            for(auto* h:{&a,&b}) {
                auto p=push(*h,false);
                h->project(cmd,p,true);
                h->finish(cmd,p,true);
            }
        });
        a.release();
        assert(!pool.expired());
        b.release();
        assert(pool.expired());
    }
    void upload(float shift,float velocity,bool flat=false) {
        for(unsigned y=0;y<H;y++) for(unsigned x=0;x<W;x++) {
            const unsigned i=y*W+x;const float u=float(x)-shift,v=float(y);
            const float c=flat?.3f:.35f+.09f*std::sin(u*.19f)+.08f*std::cos(v*.23f)+.06f*std::sin((u+v)*.11f);
            for(unsigned k=0;k<3;k++)src[4*i+k]=c;
            src[4*i+3]=.375f;mv[2*i]=velocity/W;mv[2*i+1]=0;
        }
        ctx.upload(shown,src.data(),src.size()*4);ctx.upload(motion,mv.data(),mv.size()*4);ctx.upload(depth,z.data(),z.size()*4);
        auto fresh=src;for(unsigned i=0;i<W*H;i++)for(unsigned k=0;k<3;k++)fresh[4*i+k]*=1.25f;
        ctx.upload(answer,fresh.data(),fresh.size()*4);
    }
    nr::SeamlessHistory::Push push(nr::SeamlessHistory& h,bool valid=true) {
        return {W,H,0,uint32_t(h.have&&valid),1,1,.05f,.08f,1,0,1,0,0,0};
    }
    void flow(const char* shaders,int resolution,bool flat) {
        nr::SeamlessHistory h;h.create(ctx,shaders,shown,answer,motion,depth,2,true,resolution);
        upload(0,0,flat);auto p=push(h);ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,true);h.finish(c,p,true);});
        std::vector<_Float16> residual(W*H*4,0),corrected(residual.size()),original(residual.size()),tone(residual.size()),engine_tone(residual.size());
        for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++) {
            unsigned i=4*(y*W+x);residual[i]=_Float16(.03f*std::sin(x*.6f)+.02f*std::cos(y*.45f));residual[i+3]=1;
        }
        ctx.upload(h.residual[h.lighting_bank()],residual.data(),residual.size()*2);
        upload(flat?0:1.6f,flat?0:-.4f,flat);p=push(h);
        ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);});
        ctx.download(h.projected,corrected.data(),corrected.size()*2);ctx.download(h.projected_tone,tone.data(),tone.size()*2);
        h.flow_enabled=false;ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);});
        ctx.download(h.projected,original.data(),original.size()*2);ctx.download(h.projected_tone,engine_tone.data(),engine_tone.size()*2);
        assert(tone==engine_tone); // optical flow must never shift neural lighting
        double detail_before=0,detail_after=0;
        for(unsigned y=20;y<H-20;y++)for(unsigned x=20;x<W-20;x++) {
            unsigned i=4*(y*W+x);float expected=.03f*std::sin((x-(flat?0:1.6f))*.6f)+.02f*std::cos(y*.45f);
            detail_before+=std::pow(float(original[i])-expected,2);detail_after+=std::pow(float(corrected[i])-expected,2);
        }
        if(!flat) assert(detail_after<detail_before*.9);else assert(original==corrected);
        h.flow_enabled=true;ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);h.finish(c,p,false);});
        std::vector<float> flow(h.flow_field.w*h.flow_field.h*4);ctx.download(h.flow_field,flow.data(),flow.size()*4);
        double before=0,after=0;unsigned accepted=0,count=0;
        for(unsigned y=4;y+4<h.flow_field.h;y++)for(unsigned x=4;x+4<h.flow_field.w;x++) {
            const unsigned i=4*(y*h.flow_field.w+x);
            for(unsigned k=0;k<4;k++)assert(std::isfinite(flow[i+k]));
            if(flat) {assert(flow[i]==0&&flow[i+1]==0&&flow[i+2]==0);continue;}
            const float dx=flow[i+2]>.25f?flow[i]:0,dy=flow[i+2]>.25f?flow[i+1]:0;
            before+=1.2*1.2;after+=(dx+1.2)*(dx+1.2)+dy*dy;count++;
            accepted+=flow[i+2]>.25f;
        }
        ctx.download(answer,out.data(),out.size()*4);
        for(unsigned i=0;i<out.size();i++) {assert(std::isfinite(out[i]));if(i%4==3)assert(out[i]==.375f);}
        printf("FLOW resolution=%d flat=%d accepted=%u/%u rms_before=%g rms_after=%g detail_mse_ratio=%g lighting_exact=1\n",resolution,flat,accepted,count,
               flat?0:std::sqrt(before/count),flat?0:std::sqrt(after/count),detail_after/std::max(detail_before,1e-12));
        if(!flat) assert(accepted>count/4&&after<before*.65);
    }
    void shadows(const char* shaders) {
        const unsigned center=(H/2)*W+W/2;
        // Deliberately exercise the one-code rejection threshold, then a
        // genuine depth change at the same color. Keep the two cases separate.
        auto run=[&](unsigned flags,unsigned interval,int histories,const std::string& kind) {
            nr::SeamlessHistory h;
            h.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,(flags&4)!=0);
            std::fill(mv.begin(),mv.end(),0);
            std::fill(z.begin(),z.end(),.7f);
            float error=0;
            for(unsigned f=0;f<4*interval;f++) {
                const unsigned age=f%interval;
                const bool full=!age;
                for(unsigned i=0;i<W*H;i++) {
                    for(unsigned k=0;k<3;k++) {
                        float v=4.f/255;
                        if(age&&kind=="noise"&&k==0) v+=1.f/255;
                        if(age&&kind=="add") v*=1.5f;
                        src[i*4+k]=v;
                    }
                    src[i*4+3]=.375f;
                    if(kind=="depth") z[i]=age?.2f:.7f;
                    if(kind=="fill") {
                        int dx=int(i%W)-int(W/2),dy=int(i/W)-int(H/2);
                        z[i]=(std::abs(dx)>2||std::abs(dy)>2)?.2f:.7f;
                        mv[i*2]=(age&&i==center)?std::nanf(""):0;
                    }
                }
                ctx.upload(shown,src.data(),src.size()*4);ctx.upload(motion,mv.data(),mv.size()*4);ctx.upload(depth,z.data(),z.size()*4);
                if(full) {
                    auto fresh=src;
                    for(unsigned i=0;i<W*H;i++)for(unsigned k=0;k<3;k++)fresh[i*4+k]+=.004f;
                    ctx.upload(answer,fresh.data(),fresh.size()*4);
                }
                auto p=push(h);p.options=flags;p.age=age;
                ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,full);});
                if(kind=="phase"&&age) {
                    // Repeat a known dark output bias separately on each skip phase.
                    std::vector<_Float16> residual(W*H*4);
                    for(unsigned i=0;i<W*H;i++) {
                        for(unsigned k=0;k<3;k++) residual[i*4+k]=_Float16(-.001f*age);
                        residual[i*4+3]=1;
                    }
                    ctx.upload(h.projected,residual.data(),residual.size()*2);
                }
                ctx.one_shot([&](VkCommandBuffer c){h.finish(c,p,full);});
                ctx.download(answer,out.data(),out.size()*4);
                for(unsigned i=0;i<out.size();i++) {assert(std::isfinite(out[i]));if(i%4==3)assert(out[i]==.375f);}
                if(age&&f>=interval*3) {
                    const float expected=src[center*4+1]+(kind=="depth"?0.f:.004f);
                    error+=std::abs(out[center*4+1]-expected);
                }
            }
            return error/(interval-1);
        };
        for(unsigned n:{2u,3u,4u}) {
            for(auto [kind,flag]:{std::pair{"noise",1u},{"add",2u},{"phase",4u},{"fill",8u}}) {
                float before=run(0,n,1,kind),after=run(flag,n,1,kind);
                printf("SHADOW %s N=%u absolute green error before=%g after=%g\n",kind,n,before,after);fflush(stdout);
                assert(after<before*.55f);
            }
            assert(run(31,n,2,"depth")<1e-6);
            assert(run(31,n,2,"noise")<.0001);
        }
    }
    void older(const char* shaders) {
        nr::SeamlessHistory h;h.create(ctx,shaders,shown,answer,motion,depth,2,false);
        // Seed two valid frames with known residuals. Current -> t-1 = -3,
        // t-1 -> t-2 = -1, so the expected older coordinate is x-4, not x-6.
        for(unsigned f=0;f<2;f++) {
            upload(0,f?-1:0,true);auto p=push(h);
            ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,true);h.finish(c,p,true);});
        }
        std::vector<_Float16> r(W*H*4,0);
        const unsigned old=h.lighting_bank()^1u;
        for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++){unsigned i=4*(y*W+x);r[i]=_Float16(float(x)*.001f);r[i+3]=1;}
        ctx.upload(h.residual[old],r.data(),r.size()*2);
        std::fill(r.begin(),r.end(),_Float16(0));ctx.upload(h.residual[h.lighting_bank()],r.data(),r.size()*2);
        upload(0,-3,true);auto p=push(h);
        ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);});ctx.download(h.projected,r.data(),r.size()*2);
        for(unsigned y=8;y<H-8;y++)for(unsigned x=8;x<W-8;x++) {
            const unsigned i=4*(y*W+x);assert(std::abs(float(r[i])-(x-4)*.001f)<.0002f);assert(float(r[i+3])>.8f);
        }
        // A closer occluder at t-1 hides the motion. Constant velocity
        // predicts x-6, and an occluder at t-2 must reject that prediction.
        std::vector<float> guide(W*H*4,.3f);
        for(unsigned i=3;i<guide.size();i+=4) guide[i]=.5f;
        ctx.upload(h.guide[h.current],guide.data(),guide.size()*4);
        auto sample=[&]{
            ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);});
            ctx.download(h.projected,r.data(),r.size()*2);
            return float(r[4*(W*40+64)]);
        };
        assert(std::abs(sample()-.058f)<.0002f);
        std::vector<float> hidden(W*H*2,std::nanf(""));
        ctx.upload(h.engine_motion,hidden.data(),hidden.size()*4);
        assert(std::abs(sample()-.058f)<.0002f);
        std::fill(hidden.begin(),hidden.end(),0.f);
        ctx.upload(h.engine_motion,hidden.data(),hidden.size()*4);
        auto changed=guide;
        for(unsigned i=0;i<changed.size();i+=4) {
            changed[i]=.9f;changed[i+1]=changed[i+2]=.01f;
            changed[i+3]=std::nextafter(.7f,0.f);
        }
        ctx.upload(h.guide[h.current],changed.data(),changed.size()*4);
        assert(sample()==0.f);
        ctx.upload(h.guide[h.current],guide.data(),guide.size()*4);
        ctx.upload(h.guide[(h.current+2)%3],guide.data(),guide.size()*4);
        assert(sample()==0.f);
        for(unsigned i=3;i<guide.size();i+=4) guide[i]=.7f;
        for(auto k:{h.current,(h.current+2)%3}) ctx.upload(h.guide[k],guide.data(),guide.size()*4);
        // With two trusted but different detail samples, blend within their range.
        for(unsigned i=3;i<r.size();i+=4) {r[i-3]=.04f;r[i]=1;}
        ctx.upload(h.residual[h.lighting_bank()],r.data(),r.size()*2);p.options=16;
        ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);});ctx.download(h.projected,r.data(),r.size()*2);
        float mixed=float(r[4*(W*40+64)]);assert(mixed>.041f&&mixed<.06f);
        // A cut must invalidate both histories, even though their data remains.
        p.valid=0;ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);h.finish(c,p,false);});
        ctx.download(h.projected,r.data(),r.size()*2);for(auto v:r)assert(v==0);
        assert(h.valid_frames==1);
        // Invalid vectors cannot fetch either history or propagate NaNs.
        upload(0,0,true);std::fill(mv.begin(),mv.end(),std::nanf(""));ctx.upload(motion,mv.data(),mv.size()*4);p=push(h);
        ctx.one_shot([&](VkCommandBuffer c){h.project(c,p,false);h.finish(c,p,false);});
        ctx.download(answer,out.data(),out.size()*4);for(auto v:out)assert(std::isfinite(v));
        puts("OLDER composed motion, selective detail fallback, cut and invalid-vector checks passed");
    }
};
int main(int argc,char** argv) try {
    if(argc!=2){puts("usage: temporal-pair <runtime shaders>");return 2;}
    const auto fused=std::filesystem::path(argv[1])/"runtime_seamless_fused.spv";
    nr::SeamlessHistory::check_extension(fused,33,96);
    try {
        nr::SeamlessHistory::check_extension(fused,31,100);
        throw std::logic_error("fused shader accepted as pair");
    } catch(const std::runtime_error&) {}
    nr::TemporalSettings budget{};
    if(nr::temporal_history_bytes(budget,128,96)!=152ull*128*96) return 3;
    if(nr::temporal_history_bytes(budget,1920,1080,3)!=392ull*1920*1080 ||
       nr::temporal_history_bytes(budget,3840,2160,3)!=392ull*3840*2160) return 10;
    budget.motion_refinement=budget.multi_scale=budget.optical_flow_lite=true;
    if(nr::temporal_history_bytes(budget,129,97)!=160ull*129*97+120ull*65*49) return 4;
    budget.history_frames=1;budget.optical_flow_resolution=100;
    if(nr::temporal_history_bytes(budget,128,96)!=(128+48+8+16+24)*128ull*96) return 5;
    nr::SeamlessHistory history;
    auto now=nr::SeamlessHistory::Clock::now();
    nr::SeamlessHistory::Timeline timeline;
    history.release_step(100,timeline.advance(now));
    for(int i=0;i<4;++i) timeline.advance(now+=std::chrono::microseconds(33333));
    float slow=history.release_step(100,timeline.logical);
    if(!(slow>.953f && slow<.955f)) return 8;
    float alpha=history.release_step(100,timeline.advance(now+std::chrono::seconds(5)));
    if(!(alpha>.784f && alpha<.786f)) return 6;
    auto previous=now-now;
    for(int ms:{16,33,40,50,100,200,250,300,350,500,5000}) {
        nr::SeamlessHistory::Timeline t;
        t.advance(now);
        auto step=t.advance(now+std::chrono::milliseconds(ms))-now;
        if(step<previous || step>std::chrono::milliseconds(67)) return 9;
        previous=step;
    }
    history.idle_frames=4;history.release();
    if(history.idle_frames || history.release_step(100,now)!=0.f) return 7;
    PairTest t;t.dense_estimate(argv[1]);t.shared_scratch(argv[1]);t.shadows(argv[1]);t.older(argv[1]);for(int r:{25,50,100})for(bool flat:{false,true})t.flow(argv[1],r,flat);
    puts("Temporal pair / Optical Flow Lite checks passed");return 0;
} catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
