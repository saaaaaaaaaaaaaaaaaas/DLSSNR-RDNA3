// Controlled inputs to isolate each quality switch on the production Vulkan pipeline.
#define NR_DITTO_FIXTURE_LIBRARY
#include "dittosr_stage.cpp"
#include "nr_seamless.hpp"

struct QualityTest: Test {
    nrvk::Context ctx;
    const unsigned w,h;
    nrvk::Context::Image shown,answer,motion,depth;
    std::vector<float> src,mv,z,output;
    QualityTest(unsigned width,unsigned height):w(width),h(height),src(w*h*4),mv(w*h*2),z(w*h),output(src.size()) {
        ctx.instance=host.instance;ctx.physical=host.physical;ctx.device=host.device;
        ctx.queue=host.queue;ctx.family=host.queue_family;ctx.mem=mem;ctx.adopted=true;
        shown=ctx.image(w,h,VK_FORMAT_R32G32B32A32_SFLOAT,true);
        answer=ctx.image(w,h,VK_FORMAT_R32G32B32A32_SFLOAT,false);
        motion=ctx.image(w,h,VK_FORMAT_R32G32_SFLOAT,false);
        depth=ctx.image(w,h,VK_FORMAT_R32_SFLOAT,true);
    }
    ~QualityTest(){for(auto* im:{&shown,&answer,&motion,&depth})ctx.destroy(*im);ctx.destroy();}
    void upload() {
        ctx.upload(shown,src.data(),src.size()*4);
        ctx.upload(motion,mv.data(),mv.size()*4);
        ctx.upload(depth,z.data(),z.size()*4);
        ctx.upload(answer,src.data(),src.size()*4);
    }
    void frame(nr::SeamlessHistory& hist,unsigned flags,unsigned age,bool cut=false,float release_alpha=0.f,bool fill=false,bool reverse=false) {
        nr::SeamlessHistory::Push p{w,h,0,uint32_t(hist.have&&!cut),1,1,.05f,.08f,1,0,0,0,0,age};
        p.reversed_z=reverse; p.fill=fill; p.options=flags; p.release_alpha=release_alpha;
        ctx.one_shot([&](VkCommandBuffer cmd){hist.project(cmd,p,age==0);hist.finish(cmd,p,age==0);});
        ctx.download(answer,output.data(),output.size()*4);
        for(unsigned k=0;k<output.size();k++) {
            assert(std::isfinite(output[k]));
            if(k%4==3||cut) assert(output[k]==src[k]);
        }
    }
    float stability_case(const char* shaders,int histories,unsigned effect,bool on) {
        nr::SeamlessHistory hist;
        unsigned flags=63u<<24;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        hist.stability=on?effect:0;
        const unsigned center=(h/2)*w+w/2;
        std::fill(mv.begin(),mv.end(),0.f);
        std::fill(z.begin(),z.end(),.9f);
        float base=effect==4?.01f:.2f;
        std::fill(src.begin(),src.end(),base);
        auto target=src;
        auto paint=[&](unsigned i,float value){
            for(unsigned k=0;k<3;k++) target[4*i+k]=value;
        };
        for(unsigned i=0;i<w*h;i++) {
            if(effect==1 && std::abs(int(i%w)-int(w/2))<3) paint(i,.23f);
            if(effect==4) paint(i,.02f);
            if(effect==8 && i==center) paint(i,.35f);
            if(effect==32) paint(i,.1f);
        }
        upload();ctx.upload(answer,target.data(),target.size()*4);frame(hist,flags,0);
        if(effect==1) {
            // A farther mismatch cannot use the foreground occlusion fallback.
            z[center]=.99f;upload();frame(hist,flags,1,false,0,true);
            z[center]=.9f;
        }
        if(effect==4) src[4*center]=.013f;
        if(effect==8 || effect==32) {
            mv[2*(center+1)]=-2.f/w;
            mv[2*(center+2)]=-2.f/w;
        }
        upload();
        bool full=effect==2 || effect==16;
        if(full) {
            for(unsigned i=0;i<w*h;i++) {
                if(effect==2) target[4*i+1]=.35f;
                else paint(i,.4f);
            }
            ctx.upload(answer,target.data(),target.size()*4);
        }
        frame(hist,flags,full?0:effect==1?2:1,false,effect==2?.25f:0.f,effect==1);
        float value=output[4*center+1];
        upload();frame(hist,flags,1,true);
        return value;
    }
    void running_test(const char* shaders,bool mismatch,unsigned quality) {
        nr::SeamlessHistory hist;
        unsigned flags=(63u<<24)|(1u<<22)|quality;
        hist.create(ctx,shaders,shown,answer,motion,depth,2,false,50,false,flags);
        auto target=src;
        // The floor at x=50 stays visible, with a narrow foreground limb
        // passing beside it. Only compatible floor pixels can restore gain.
        for(unsigned age=0;age<3;age++) {
            for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
                unsigned i=y*w+x;
                bool arm=x>=56 && x<=63;
                bool patch=x>=46 && x<55;
                z[i]=arm?.6f:patch||!mismatch?.95f:.85f;
                mv[2*i]=0;
                mv[2*i+1]=arm?0.f:-4.f/h;
                for(int k=0;k<3;k++) {
                    src[4*i+k]=arm?.05f:.25f;
                    target[4*i+k]=arm?.05f:patch?.25f:.28f;
                }
                src[4*i+3]=target[4*i+3]=1;
            }
            upload();
            if(!age) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,flags,age);
            float expected=age&&!mismatch?.28f:.25f;
            assert(std::abs(output[4*((h/2)*w+50)]-expected)<.002f);
            assert(std::abs(output[4*((h/2)*w+58)]-.05f)<.002f);
        }
    }
    void second_skip_test(const char* shaders,bool mismatch,unsigned quality) {
        nr::SeamlessHistory hist;
        unsigned flags=(63u<<24)|(1u<<22)|quality;
        hist.create(ctx,shaders,shown,answer,motion,depth,2,false,50,false,flags);
        // At age two, pixel 49 is uncovered. Pixel 35 was at the same
        // offset from the edge on the last full frame.
        for(unsigned age=0;age<3;age++) {
            auto target=src;
            for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
                unsigned i=y*w+x;
                bool near=x>=40+7*age;
                bool strip=x>=32&&x<40;
                z[i]=near?.6f:(mismatch&&strip?.8f:.95f);
                mv[2*i]=near?-7.f/w:0.f;
                mv[2*i+1]=0.f;
                for(int k=0;k<3;k++) {
                    src[4*i+k]=near?.05f:.4f;
                    target[4*i+k]=near?.05f:strip?.45f:.4f;
                }
                src[4*i+3]=target[4*i+3]=1;
            }
            upload();
            if(!age) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,flags,age,false,0.f,true);
            float expected=age<2?.05f:mismatch?.4f:.45f;
            assert(std::abs(output[4*((h/2)*w+49)]-expected)<.002f);
        }
    }
    void halo_test(const char* shaders,int histories,bool moving,unsigned quality) {
        nr::SeamlessHistory hist;
        unsigned flags=(63u<<24)|(1u<<22)|quality;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        // Dark foreground on the right, a narrow false shadow next to it,
        // and uniform genuine NR darkening over the whole background.
        auto target=src;
        for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
            unsigned i=y*w+x;
            bool near=x>=60;
            z[i]=near?.6f:.95f;
            mv[2*i]=0;
            mv[2*i+1]=near&&moving?3.f/h:0;
            for(int k=0;k<3;k++) {
                src[4*i+k]=near?.05f:.4f;
                target[4*i+k]=near?.03f:x>=54?.15f:.35f;
            }
            src[4*i+3]=target[4*i+3]=1;
        }
        for(unsigned age=0;age<3;age++) {
            upload();
            if(!age) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,flags,age);
            auto at=[&](unsigned x){return output[4*((h/2)*w+x)];};
            assert(std::abs(at(57)-(moving?.346f:.15f))<.002f);
            assert(std::abs(at(61)-.03f)<.001f);
            assert(std::abs(at(30)-.35f)<.001f);
        }
    }
    void slope_test(const char* shaders,int histories,bool protect,bool reverse) {
        nr::SeamlessHistory hist;
        unsigned flags=3u|(1u<<19)|(63u<<24)|(protect?1u<<22:0u);
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        // A camera advancing parallel to a plane: inverse depth at each screen
        // row is constant, but depth along the motion vector changes rapidly.
        for(unsigned age=0;age<3;age++) {
            auto target=src;
            for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
                unsigned i=y*w+x;
                src[4*i+3]=target[4*i+3]=1;
                for(unsigned k=0;k<3;k++) {
                    src[4*i+k]=.08f;
                    target[4*i+k]=.12f;
                }
                float row=float(y+1)/h;
                z[i]=1.f-.02f*row;
                if(age && x>=w/2) z[i]=.5f;
                if(reverse) z[i]=1.f-z[i];
                mv[2*i]=0;
                mv[2*i+1]=-12.f*row*row/h;
            }
            upload();
            if(!age) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,flags,age,false,.32f,true,reverse);
            if(!age) continue;
            float floor=output[4*((h-1)*w+12)], cut=output[4*((h-1)*w+w-10)];
            printf("Slope histories=%d reverse=%d protection=%d age=%u floor=%g occluder=%g\n",histories,reverse,protect,age,floor,cut);
            fflush(stdout);
            assert(std::abs(cut-.08f)<.001f);
            if(protect) assert(std::abs(floor-.12f)<.001f);
        }
    }
    void ground_test(const char* shaders,int histories,bool protect) {
        nr::SeamlessHistory hist;
        unsigned flags=3u|(1u<<19)|(63u<<24)|(protect?1u<<22:0u);
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        // Same chroma and unresolved depth: the floor moves down four pixels.
        // A dark boot leaves the centre, while a second boot stays at the edge.
        std::fill(z.begin(),z.end(),.7f);
        for(unsigned age=0;age<3;age++) {
            auto target=src;
            for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
                unsigned i=y*w+x;
                bool boot=y>=h-24 && ((!age && x>=40 && x<=50) || x>=80);
                // Bottom left: a joint moves by 4.5 pixels per frame. The last
                // row is stone but bilinear reprojection straddles the joint.
                bool joint=x<24 && y>=h-9+age*9/2 && y<h-5+age*9/2;
                bool dark=boot||joint;
                for(int k=0;k<3;k++) {
                    src[4*i+k]=dark?.023f:.055f;
                    target[4*i+k]=dark?.002f:.055f;
                }
                src[4*i+3]=target[4*i+3]=1;
                mv[2*i]=0;
                mv[2*i+1]=boot?0.f:(x==78?8.f:x<24?-4.5f:-4.f)/h;
            }
            upload();
            if(!age) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,flags,age,false,.17f,true);
            if(!age) continue;
            auto bottom=[&](unsigned x){return output[4*((h-1)*w+x)];};
            printf("Ground history=%d protection=%d age=%u left=%g revealed=%g offscreen=%g boot=%g\n",
                   histories,protect,age,bottom(10),bottom(45),bottom(78),bottom(90));
            fflush(stdout);
            assert(std::abs(bottom(90)-.002f)<.001f);
            if(protect) {
                assert(std::abs(bottom(10)-.055f)<.001f);
                assert(std::abs(bottom(45)-.055f)<.001f);
                assert(std::abs(bottom(78)-.055f)<.001f);
            }
        }
    }
    void fill_confidence(const char* shaders,int histories,bool donors) {
        nr::SeamlessHistory hist;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,0);
        std::fill(src.begin(),src.end(),.25f);
        std::fill(z.begin(),z.end(),.7f);
        std::fill(mv.begin(),mv.end(),0);
        upload(); frame(hist,0,0);
        unsigned center=w*(h/2)+w/2;
        if(donors) mv[2*center]=2.f;
        else std::fill(mv.begin(),mv.end(),2.f);
        std::vector<_Float16> data(4*w*h);
        for(unsigned age=1;age<=3;++age) {
            upload(); frame(hist,0,age,false,.32f,true);
            std::fill(mv.begin(),mv.end(),0);
            ctx.download(hist.tone[hist.rotation&1],data.data(),data.size()*2);
            float a=data[4*center+3];
            assert(donors ? a>.15f && a<.22f : a==0.f);
            ctx.download(hist.residual[hist.rotation&1],data.data(),data.size()*2);
            assert(data[4*center+3]==0.f);
        }
    }
    // Phase-aligned detail with no lighting change. Track the same sinusoid
    // through all three skips without injecting a new residual between skips.
    void repeated_detail(const char* shaders,int histories,unsigned axis) {
        float errors[2][3]{};
        for(unsigned cubic:{0u,1u}) {
            nr::SeamlessHistory hist;
            unsigned flags=cubic?40u:8u;
            hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
            std::fill(src.begin(),src.end(),.3f);
            std::fill(z.begin(),z.end(),.7f);
            std::fill(mv.begin(),mv.end(),0.f);
            upload();frame(hist,flags,0);
            std::vector<_Float16> edit(4*w*h);
            for(unsigned i=0;i<w*h;++i) {
                float coord=axis?i/w:i%w;
                edit[4*i]=_Float16(.04f*std::sin(.9f*coord));
                edit[4*i+3]=1;
                mv[i*2+axis]=.35f/(axis?h:w);
            }
            ctx.upload(hist.residual[hist.lighting_bank()],edit.data(),edit.size()*2);
            for(unsigned age=1;age<=3;++age) {
                upload();frame(hist,flags,age);
                for(unsigned i=8;i+8<(axis?h:w);++i) {
                    unsigned k=axis?i*w+w/2:(h/2)*w+i;
                    float ideal=.04f*std::sin(.9f*(float(i)+.35f*age));
                    errors[cubic][age-1]+=std::abs(output[4*k]-.3f-ideal)/((axis?h:w)-16);
                }
            }
        }
        for(unsigned k=0;k<3;++k) {
            printf("Detail axis=%u histories=%d skip=%u MAE linear=%g cubic=%g\n",
                   axis,histories,k+1,errors[0][k],errors[1][k]);
            assert(errors[1][k]<errors[0][k]);
        }
    }
    void fill_color(const char* shaders,int histories,bool barrier) {
        nr::SeamlessHistory hist;
        constexpr unsigned flags=8;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        std::fill(src.begin(),src.end(),.25f);
        std::fill(z.begin(),z.end(),.7f);
        std::fill(mv.begin(),mv.end(),0.f);
        upload();
        auto fresh=src;
        for(unsigned i=0;i<w*h;++i) {
            fresh[4*i]=.25f*std::exp2(.08f);
            fresh[4*i+2]=.25f*std::exp2(-.08f);
        }
        ctx.upload(answer,fresh.data(),fresh.size()*4);
        frame(hist,flags,0);
        unsigned center=w*(h/2)+w/2;
        mv[2*center]=2.f;
        if(barrier) {
            std::fill(z.begin(),z.end(),.1f);
            z[center]=.7f;
        }
        upload();frame(hist,flags,1,false,0,true);
        float tint=output[4*center]-output[4*center+2];
        if(barrier) assert(std::abs(tint)<.0001f);
        else assert(tint>.02f && tint<.04f);
    }
    void release_test(const char* shaders,int histories,int fps,int n) {
        nr::SeamlessHistory hist;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,0);
        std::fill(mv.begin(),mv.end(),0); std::fill(z.begin(),z.end(),.7f);
        std::fill(src.begin(),src.end(),.25f);
        using Clock=nr::SeamlessHistory::Clock;
        const auto start=Clock::time_point{}+std::chrono::seconds(1);
        assert(hist.release_step(100,start)==0);
        upload(); frame(hist,0,0);
        auto target=src;
        for(size_t i=0;i<target.size();i+=4) {target[i]=.25f*std::exp2(.1f);target[i+1]=.25f*std::exp2(-.1f);}
        // This step fits inside the clamp and isolates the exponential response.
        float first=0;
        for(int i=1;i<=fps/10;++i) {
            const auto now=start+std::chrono::nanoseconds(1000000000LL*i/fps);
            float a=hist.release_step(100,now);
            upload();
            if((i-1)%n==0) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,0,(i-1)%n,false,a);
            float progress=.1f*(1-std::pow(.1f,10.f*i/fps));
            if(i==1) first=output[0];
            assert(std::abs(std::log2(output[0]*4)-progress)<.004f);
            assert(std::abs(std::log2(output[1]*4)+progress)<.004f);
            assert(std::abs(output[2]-.25f)<.001f);
        }
        printf("Release 100 ms histories=%d fps=%d N=%d red first=%g final=%g\n",histories,fps,n,first,output[0]);
        upload(); frame(hist,0,0,true,.1f);
        // A one-stop jump must clamp stale history even under unit trust.
        upload();
        for(size_t i=0;i<target.size();i+=4) {target[i]=.5f;target[i+1]=.125f;}
        ctx.upload(answer,target.data(),target.size()*4);
        frame(hist,0,0,false,.1f);
        assert(output[0]>.45f && output[1]<.14f);
    }
    float measure(const char* shaders,unsigned test,unsigned flags,int histories) {
        nr::SeamlessHistory hist;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        const unsigned center=(h/2)*w+w/2;
        std::fill(mv.begin(),mv.end(),0);std::fill(z.begin(),z.end(),.7f);
        std::fill(src.begin(),src.end(),.3f);
        std::vector<_Float16> edit(src.size(),0);
        for(unsigned i=0;i<w*h;i++) {
            float x=int(i%w)-int(w/2);
            src[4*i+3]=.375f;
            float v=test==32?.04f*std::sin(.9f*x):.04f;
            if(test==128&&i!=center) v=0;
            if(test==512) {
                float input=.3f+.035f*x;
                if(std::abs(x)>1) input=.3f;
                if(i==center) input=.33f;
                for(int k=0;k<3;k++) src[4*i+k]=input;
                v=.3f*(input-.3f);
            }
            for(int k=0;k<3;k++) edit[4*i+k]=_Float16(v);
            edit[4*i+3]=_Float16(test==512&&i==center?0:1);
        }
        if(test==256) z[center+5]=.1f;
        upload();frame(hist,flags,0);
        if(test==32) mv[center*2]=.5f/w;
        if(test==64) for(int k=0;k<3;k++) src[4*center+k]=.65f;
        if(test==256) mv[center*2]=5.f/w;
        upload();
        for(int cycle=0;cycle<(test==1024?3:1);cycle++) {
            if(cycle) {upload();frame(hist,flags,0);}
            ctx.upload(hist.residual[hist.lighting_bank()],edit.data(),edit.size()*2);
            frame(hist,flags,1);
        }
        float expected=test==32?.04f*std::sin(.45f):test==256?.04f:test==512?.009f:0;
        float error=std::abs(output[center*4]-src[center*4]-expected);
        frame(hist,flags,1,true);
        return error;
    }
    // A slowly changing full-NR gain on a static surface. No true detail
    // changes. A cut on a skipped frame must erase the predicted lighting.
    float ramp(const char* shaders,int histories,bool prediction,float release) {
        const unsigned flags=prediction ? (1u<<23)|(41u<<24)|(1u<<30) : 0;
        nr::SeamlessHistory hist;
        hist.create(ctx,shaders,shown,answer,motion,depth,histories,false,50,false,flags);
        std::fill(mv.begin(),mv.end(),0);
        std::fill(z.begin(),z.end(),.7f);
        std::fill(src.begin(),src.end(),.3f);
        float error=0;
        for(unsigned i=0;i<12;i++) {
            upload();
            const float target=.3f*std::exp2(.005f*i);
            if(i%3==0) {
                auto fresh=src;
                for(unsigned k=0;k<w*h;k++) for(unsigned ch=0;ch<3;ch++) fresh[4*k+ch]=target;
                ctx.upload(answer,fresh.data(),fresh.size()*4);
            }
            frame(hist,flags,i%3,false,release);
            if(i>=7&&i%3) error+=std::abs(output[0]-target);
        }
        frame(hist,flags,1,true);
        return error/4;
    }
    void benchmark(const char* shaders,unsigned flags) {
        nr::SeamlessHistory hist;
        hist.create(ctx,shaders,shown,answer,motion,depth,2,false,50,(flags&4)!=0,flags);
        for(unsigned i=0;i<w*h;i++) {
            const float x=i%w,y=i/w;
            float base=.32f+.13f*std::sin(x*.13f)*std::cos(y*.11f);
            for(int k=0;k<3;k++) src[4*i+k]=base;
            src[4*i+3]=1;mv[i*2]=.6f/w;mv[i*2+1]=.25f/h;z[i]=.7f;
        }
        upload();
        auto fresh=src;
        for(unsigned i=0;i<w*h;i++) for(int k=0;k<3;k++)
            fresh[4*i+k]=src[4*i+k]*1.12f+.008f*std::sin(float(i%w)*.9f);
        VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(ctx.physical,&props);
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType=VK_QUERY_TYPE_TIMESTAMP;qi.queryCount=2;
        VkQueryPool queries{};ck(vkCreateQueryPool(ctx.device,&qi,nullptr,&queries));
        std::vector<double> times;
        for(unsigned f=0;f<28;f++) {
            if(f%2==0) ctx.upload(answer,fresh.data(),fresh.size()*4);
            nr::SeamlessHistory::Push p{w,h,0,uint32_t(hist.have),1,1,.05f,.08f,1,0,1,0,0,f%2};
            p.options=flags;
            ctx.one_shot([&](VkCommandBuffer cmd){
                vkCmdResetQueryPool(cmd,queries,0,2);
                vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,queries,0);
                hist.project(cmd,p,f%2==0);hist.finish(cmd,p,f%2==0);
                vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,queries,1);
            });
            uint64_t ticks[2];
            ck(vkGetQueryPoolResults(ctx.device,queries,0,2,sizeof(ticks),ticks,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
            if(f>=6&&f%2) times.push_back((ticks[1]-ticks[0])*props.limits.timestampPeriod*1e-6);
        }
        vkDestroyQueryPool(ctx.device,queries,nullptr);
        std::sort(times.begin(),times.end());
        printf("BENCH %ux%u mask=%u median_ms=%.4f\n",w,h,flags,times[times.size()/2]);fflush(stdout);
    }
};
int main(int argc,char** argv) {
    if(argc<2) return 2;
    if(argc>2) {
        QualityTest t(1280,720);
        for(int i=2;i<argc;i++) t.benchmark(argv[1],unsigned(std::atoi(argv[i])));
        return 0;
    }
    QualityTest t(97,65);
    for(int histories:{1,2}) for(unsigned effect=1;effect<=32;effect*=2) {
        if(histories==1 && effect==1) continue;
        float off=t.stability_case(argv[1],histories,effect,false);
        float on=t.stability_case(argv[1],histories,effect,true);
        printf("Stability histories=%d effect=%u off=%g on=%g\n",histories,effect,off,on);
        fflush(stdout);
        if(effect==8 || effect==16) assert(on<off-.001f);
        else assert(on>off+.001f);
    }
    for(unsigned quality:{0u,8u,40u}) {
        for(bool mismatch:{false,true}) t.running_test(argv[1],mismatch,quality);
        for(bool mismatch:{false,true}) t.second_skip_test(argv[1],mismatch,quality);
        for(int histories:{1,2}) for(bool moving:{false,true}) t.halo_test(argv[1],histories,moving,quality);
    }
    for(int histories:{1,2}) for(bool protect:{false,true}) for(bool reverse:{false,true})
        t.slope_test(argv[1],histories,protect,reverse);
    for(int histories:{1,2}) for(bool protect:{false,true}) t.ground_test(argv[1],histories,protect);
    for(int histories:{1,2}) for(int fps:{30,60,120}) for(int n:{2,3,4})
        t.release_test(argv[1],histories,fps,n);
    for(int histories:{1,2}) {
        for(unsigned axis:{0u,1u}) t.repeated_detail(argv[1],histories,axis);
        for(bool barrier:{false,true}) t.fill_color(argv[1],histories,barrier);
    }
    for(int histories:{1,2}) for(bool donors:{false,true}) t.fill_confidence(argv[1],histories,donors);
    for(int histories:{1,2}) for(float release:{0.f,.32f}) {
        float before=t.ramp(argv[1],histories,false,release),after=t.ramp(argv[1],histories,true,release);
        printf("Lighting ramp histories=%d MAE before=%g after=%g\n",histories,before,after);
        assert(after<before);
    }
    for(int histories:{1,2}) for(unsigned flag=32;flag<=2048;flag*=2) {
        float before=t.measure(argv[1],flag,0,histories),after=t.measure(argv[1],flag,flag,histories);
        printf("QUALITY histories=%d mask=%u error before=%g after=%g\n",histories,flag,before,after);fflush(stdout);
        assert(after<before*.95f);
    }
}
