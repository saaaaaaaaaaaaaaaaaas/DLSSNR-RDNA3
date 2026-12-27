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
    void frame(nr::SeamlessHistory& hist,unsigned flags,unsigned age,bool cut=false,float release_alpha=0.f) {
        nr::SeamlessHistory::Push p{w,h,0,uint32_t(hist.have&&!cut),1,1,.05f,.08f,1,0,0,0,0,age};
        p.options=flags; p.release_alpha=release_alpha;
        ctx.one_shot([&](VkCommandBuffer cmd){hist.project(cmd,p);hist.finish(cmd,p,age==0);});
        ctx.download(answer,output.data(),output.size()*4);
        for(unsigned k=0;k<output.size();k++) {
            assert(std::isfinite(output[k]));
            if(k%4==3||cut) assert(output[k]==src[k]);
        }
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
        for(size_t i=0;i<target.size();i+=4) {target[i]=.5f;target[i+1]=.125f;}
        float first=0;
        for(int i=1;i<=fps/10;++i) {
            const auto now=start+std::chrono::nanoseconds(1000000000LL*i/fps);
            float a=hist.release_step(100,now);
            upload();
            if((i-1)%n==0) ctx.upload(answer,target.data(),target.size()*4);
            frame(hist,0,(i-1)%n,false,a);
            float progress=1-std::pow(.1f,10.f*i/fps);
            if(i==1) first=output[0];
            assert(std::abs(std::log2(output[0]*4)-progress)<.004f);
            assert(std::abs(std::log2(output[1]*4)+progress)<.004f);
            assert(std::abs(output[2]-.25f)<.001f);
        }
        printf("Release 100 ms histories=%d fps=%d N=%d red first=%g final=%g\n",histories,fps,n,first,output[0]);
        upload(); frame(hist,0,0,true,.1f);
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
            ctx.upload(hist.residual[hist.current],edit.data(),edit.size()*2);
            frame(hist,flags,1);
        }
        float expected=test==32?.04f*std::sin(.45f):test==256?.04f:test==512?.009f:0;
        float error=std::abs(output[center*4]-src[center*4]-expected);
        frame(hist,flags,1,true);
        return error;
    }
    // A slowly changing full-NR gain on a static surface. No true detail
    // changes. A cut on a skipped frame must erase the predicted lighting.
    float ramp(const char* shaders,int histories,bool prediction) {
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
            frame(hist,flags,i%3);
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
                hist.project(cmd,p);hist.finish(cmd,p,f%2==0);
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
    for(int histories:{1,2}) for(int fps:{30,60,120}) for(int n:{2,3,4})
        t.release_test(argv[1],histories,fps,n);
    for(int histories:{1,2}) {
        float before=t.ramp(argv[1],histories,false),after=t.ramp(argv[1],histories,true);
        printf("Lighting ramp histories=%d MAE before=%g after=%g\n",histories,before,after);
        assert(after<before);
    }
    for(int histories:{1,2}) for(unsigned flag=32;flag<=2048;flag*=2) {
        float before=t.measure(argv[1],flag,0,histories),after=t.measure(argv[1],flag,flag,histories);
        printf("QUALITY histories=%d mask=%u error before=%g after=%g\n",histories,flag,before,after);fflush(stdout);
        assert(after<before*.95f);
    }
}
