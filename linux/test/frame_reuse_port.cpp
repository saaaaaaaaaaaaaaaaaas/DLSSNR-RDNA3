// A Vulkan integration check of upstream frame reuse on RDNA3.
// Static inputs and an identity network exercise cadence, resets, and output lifetime.
#define NR_DITTO_FIXTURE_LIBRARY
#include "dittosr_stage.cpp"
#include "nr_frame_reuse.hpp"
#include "nr_gpu_completion.hpp"
#include "nr_runtime.hpp"

static void reuse_mode(nr::frame_reuse::Stage::Config& c) {
    const int mode=std::getenv("NR_TEST_REUSE_MODE")?std::atoi(std::getenv("NR_TEST_REUSE_MODE")):0;
    c.bidi=mode==0||mode==3;c.bidi_whole=mode==3;c.uni_whole=mode==2;c.delay=mode!=3;
    c.period=mode==1||mode==2 ? (std::getenv("NR_TEST_REUSE_PERIOD")?std::atoi(std::getenv("NR_TEST_REUSE_PERIOD")):3):2;
}

int main(int argc,char** argv) {
    if(argc<2 || argc>3) { std::fprintf(stderr,"usage: frame_reuse_port <frame-reuse shaders> [installed root]\n"); return 2; }
    nr::set_log_sink(log_sink);
    std::unique_ptr<nrvk::Context> engine_context;
    if(argc==3) { engine_context=std::make_unique<nrvk::Context>();engine_context->create(); }
    Test t(true,engine_context.get());
    constexpr uint32_t W=64,H=48;
    t.begin();
    auto input=t.image(W,H,VK_FORMAT_R16G16B16A16_SFLOAT);
    auto output=t.image(W,H,VK_FORMAT_R16G16B16A16_SFLOAT);
    auto motion=t.image(W,H,VK_FORMAT_R16G16B16A16_SFLOAT);
    auto depth=t.image(W,H,VK_FORMAT_D32_SFLOAT);
    t.clear(input,.25f,.5f,.75f);t.clear(output,0.f,0.f,0.f);
    t.clear(motion,0.f,0.f,0.f);t.clear(depth,.5f,0.f,0.f);t.barrier();t.end();
    for(bool delayed : {true}) {
        nr::frame_reuse::Stage::Config config{};config.width=W;config.height=H;config.frame_format=input.format;
        config.guides={W,H,W,H};config.delay=delayed;reuse_mode(config);
        nr::frame_reuse::Stage stage(t.host,config,argv[1]);
        nr::renodx::StageFrame frame{};frame.colour=t.frame(input);frame.output=t.frame(output);
        frame.motion=t.frame(motion);frame.depth=t.frame(depth);frame.fast_motion_available=true;
        frame.motion_scale_x=1.f/W;frame.motion_scale_y=1.f/H;
        unsigned calls=0;
        for(unsigned i=0;i<12;++i) {
            frame.reset=(i==0||i==6);
            t.begin();
            auto ticket=std::make_shared<nr::gpu::Recording>();
            nr::gpu::Scope scope(ticket);
            auto result=stage.record(t.cmd,frame,[&](VkCommandBuffer cmd,const nr::renodx::StageFrame& f) {
                ++calls;nr::frame_reuse::Stage::pass_input(cmd,f);return 1u;
            },{});
            assert(result.ok);t.end();ticket->submitted([] { return true; });ticket->seal();
            auto answer=t.read(output);
            for(float x:answer) assert(std::isfinite(x));
            if(i==5||i==11) for(size_t p=0;p<answer.size();p+=4) {
                assert(std::abs(answer[p]-.25f)<.02f);
                assert(std::abs(answer[p+1]-.5f)<.02f);
                assert(std::abs(answer[p+2]-.75f)<.02f);
            }
        }
        t.begin();auto ticket=std::make_shared<nr::gpu::Recording>();
        { nr::gpu::Scope scope(ticket);stage.flush(t.cmd);t.end();ticket->submitted([] { return true; });ticket->seal(); }
        const auto stats=stage.stats();
        std::printf("frame reuse delayed=%d frames=%llu computed=%llu calls=%u\n",delayed,
                    (unsigned long long)stats.frames,(unsigned long long)stats.computed,calls);
        assert(stats.frames==12 && stats.computed>0 && stats.computed<stats.frames);
    }
    {
        nr::frame_reuse::Stage::Config config{};config.width=W;config.height=H;config.frame_format=input.format;
        config.guides={W,H,W,H};config.delay=true;reuse_mode(config);
        nr::frame_reuse::Stage stage(t.host,config,argv[1]);
        nr::renodx::StageFrame frame{};frame.colour=t.frame(input);frame.output=t.frame(output);
        frame.motion=t.frame(motion);frame.depth=t.frame(depth);frame.fast_motion_available=true;
        frame.motion_scale_x=1.f/W;frame.motion_scale_y=1.f/H;
        unsigned delayed_frames=0,calls=0;
        for(unsigned i=0;i<12;++i) {
            const float value=.1f+.025f*i;
            frame.reset=i==0;
            t.begin();t.clear(input,value,value,value);t.clear(motion,1.f,0.f,0.f);t.barrier();
            auto ticket=std::make_shared<nr::gpu::Recording>();nr::gpu::Scope scope(ticket);
            auto result=stage.record(t.cmd,frame,[&](VkCommandBuffer cmd,const nr::renodx::StageFrame& f) {
                ++calls;nr::frame_reuse::Stage::pass_input(cmd,f);return 1u;
            },{});
            assert(result.ok);t.end();ticket->submitted([] { return true; });ticket->seal();
            auto answer=t.read(output);
            if(result.shown_late && i>=result.shown_late) {
                const size_t centre=4*(size_t(H/2)*W+W/2);
                const float expected=.1f+.025f*(i-result.shown_late);
                assert(std::abs(answer[centre]-expected)<.02f);
                ++delayed_frames;
            }
        }
        t.begin();auto ticket=std::make_shared<nr::gpu::Recording>();
        { nr::gpu::Scope scope(ticket);stage.flush(t.cmd);t.end();ticket->submitted([] { return true; });ticket->seal(); }
        assert((config.bidi ? delayed_frames>4 : delayed_frames==0) && calls<12);
        std::printf("frame reuse moving guides: %u delayed frames, %u network calls\n",delayed_frames,calls);
    }
    std::puts("Frame reuse static cadence, identity and reset: PASS");
    if(argc==3) {
        nr::RuntimeConfig rc{};rc.root=argv[2];rc.width=W;rc.height=H;rc.colour_format=input.format;
        if(const char* layers=std::getenv("FRAME_REUSE_TEST_LAYERS")) rc.layers=std::atoi(layers);
        rc.reuse=true;
        nr::TemporalConfig tc{};tc.enable=true;tc.shaders=std::string(argv[2])+"/dlssnr-amd/shaders/temporal";
        nr::Runtime runtime(t.host,rc,nr::ControlMaskConfig{},tc);
        if(std::getenv("FRAME_REUSE_TEST_LAYERS")) assert(runtime.layers()==rc.layers);
        nr::Controls controls{};controls.reuse_every=1;
        nr::frame_reuse::Stage::Config config{};config.width=W;config.height=H;config.frame_format=input.format;
        config.guides={W,H,W,H};config.delay=true;reuse_mode(config);
        nr::frame_reuse::Stage stage(t.host,config,argv[1]);
        nr::renodx::StageFrame frame{};frame.colour=t.frame(input);frame.output=t.frame(output);
        frame.motion=t.frame(motion);frame.depth=t.frame(depth);frame.fast_motion_available=true;
        frame.motion_scale_x=1.f/W;frame.motion_scale_y=1.f/H;
        unsigned calls=0,dispatches=0;
        for(unsigned i=0;i<12;++i) {
            frame.reset=(i==0||i==6);
            t.begin();t.clear(input,.1f+.025f*i,.4f,.7f);t.clear(motion,1.f,0.f,0.f);t.barrier();
            auto ticket=std::make_shared<nr::gpu::Recording>();nr::gpu::Scope scope(ticket);
            const auto result=stage.record(t.cmd,frame,[&](VkCommandBuffer cmd,const nr::renodx::StageFrame& f) {
                ++calls;
                nr::EngineFrame e{};e.colour=f.colour;e.target=f.output;e.motion=f.motion;e.depth=f.depth;
                e.motion_scale_x=f.motion_scale_x;e.motion_scale_y=f.motion_scale_y;
                e.depth_inverted=f.depth_inverted;e.reset=f.reset;e.feature=1;
                const auto split=stage.split();
                nr::EngineResult r{};
                if(split.tail) {
                    std::vector<nr::NetworkSplit> parts(1+split.rest_count);
                    for(size_t k=0;k<parts.size();++k) {
                        parts[k].second=k?split.rest[k-1]:split.tail;
                        const float cut=split.cuts?split.cuts[k]:float(k+1)*split.share;
                        parts[k].before_step=uint32_t(std::lround(cut*runtime.network_steps()));
                        parts[k].next=k+1<parts.size()?&parts[k+1]:nullptr;
                    }
                    r=runtime.record_engine_split(cmd,e,controls,parts[0]);
                } else r=runtime.record_engine(cmd,e,controls);
                dispatches+=r.frame.network_dispatches;
                return r.frame.network_dispatches ? 1u : 0u;
            },{});
            assert(result.ok);t.end();ticket->submitted([] { return true; });ticket->seal();
            for(float x:t.read(output)) assert(std::isfinite(x));
        }
        t.begin();auto ticket=std::make_shared<nr::gpu::Recording>();
        { nr::gpu::Scope scope(ticket);stage.flush(t.cmd);t.end();ticket->submitted([] { return true; });ticket->seal(); }
        assert(calls>0 && calls<12 && dispatches>0);
        std::printf("Frame reuse with real NR: %u network calls, %u dispatches: PASS\n",calls,dispatches);
        nr::RuntimeConfig isolated=rc;isolated.share=runtime.share_for(W,H);isolated.own_act=true;
        assert(isolated.share);
        nr::Runtime separate(t.host,isolated,nr::ControlMaskConfig{},tc);
        t.begin();auto isolated_output=t.image(W,H,input.format);
        auto other_input=t.image(W,H,input.format);auto other_motion=t.image(W,H,motion.format);auto other_depth=t.image(W,H,depth.format);
        t.clear(input,.25f,.5f,.75f);t.clear(other_input,.25f,.5f,.75f);t.clear(other_motion,0.f,0.f,0.f);t.clear(other_depth,.5f,0.f,0.f);t.end();
        nr::EngineFrame ef{};ef.colour=t.frame(input);ef.target=t.frame(isolated_output);
        ef.motion=t.frame(motion);ef.depth=t.frame(depth);ef.reset=true;ef.feature=101;
        ef.motion_scale_x=1.f/W;ef.motion_scale_y=1.f/H;
        VkCommandBuffer tail{};
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=t.pool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
        ck(vkAllocateCommandBuffers(t.host.device,&ai,&tail));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        ck(vkBeginCommandBuffer(tail,&bi));
        t.begin();
        nr::NetworkSplit part{tail,separate.network_steps()/2,0};
        separate.record_engine_split(t.cmd,ef,controls,part);
        ck(vkEndCommandBuffer(tail));t.end();
        // Another complete run on the shared weights must not overwrite the
        // private FP16 activations retained between the two split parts.
        t.begin();auto ordinary=ef;ordinary.colour=t.frame(other_input);ordinary.motion=t.frame(other_motion);ordinary.depth=t.frame(other_depth);
        ordinary.target=t.frame(output);ordinary.feature=102;
        runtime.record_engine(t.cmd,ordinary,controls);t.end();
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&tail;
        ck(vkQueueSubmit(t.host.queue,1,&si,VK_NULL_HANDLE));ck(vkQueueWaitIdle(t.host.queue));
        const auto split_answer=t.read(isolated_output);
        t.begin();separate.record_engine(t.cmd,ef,controls);t.end();
        const auto whole_answer=t.read(isolated_output);
        assert(split_answer==whole_answer);
        vkFreeCommandBuffers(t.host.device,t.pool,1,&tail);
        std::puts("Private RDNA3 activation/twin arena survives an interleaved whole run: EXACT");
    }
}
