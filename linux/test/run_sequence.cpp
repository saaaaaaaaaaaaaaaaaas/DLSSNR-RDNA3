// run_sequence <root> <width> <height> <frames> <reuse_every> <in %02d.rgba8> <motion %02d.f32> <out %02d.rgba8>
//
// Consecutive frames through nr::Runtime::record_engine, the way an upscaler host feeds them: the frame as
// FP16, and per frame the engine's backward motion (this frame's pixel -> where it was in the previous frame,
// as a uv offset: two floats a pixel, in <motion>; frame 0's is not read). With reuse_every >= 2 the runtime
// runs the network on every Nth frame and carries its edit across the others (RuntimeConfig::reuse). The
// runtime is always built with reuse allowed, so reuse_every 0 or 1 - the network on every frame - takes the
// same paths and is the reference to score the others against. Prints what each frame cost (wall time of
// the submit, GPU idle) and whether it was reused; writes each frame's answer as RGBA8.
#include "nr_runtime.hpp"
#include "nr_renodx.hpp"
#include "nrvk.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iterator>

static uint16_t to_half(float f) {      // round to nearest even, signed, flushes below the half normal range
    uint32_t u; std::memcpy(&u, &f, 4);
    const uint32_t sign = (u >> 16) & 0x8000u;
    const int exponent = int((u >> 23) & 0xFF) - 127 + 15;
    if (exponent <= 0) return uint16_t(sign);
    if (exponent >= 31) return uint16_t(sign | (((u >> 23) & 255u) == 255u ? 0x7e00u : 0x7bffu));
    uint32_t h = (uint32_t(exponent) << 10) | ((u & 0x7FFFFFu) >> 13);
    const uint32_t rest = u & 0x1FFFu;
    if (rest > 0x1000u || (rest == 0x1000u && (h & 1u))) ++h;
    return uint16_t(sign | h);
}
static float from_half(uint16_t h) {
    const int e = (h >> 10) & 0x1F, m = h & 0x3FF;
    const float v = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(float(m | 0x400), e - 25);
    return (h & 0x8000) ? -v : v;
}
static std::vector<uint8_t> slurp(const char* pattern, int index) {
    char path[1024]; std::snprintf(path, sizeof path, pattern, index);
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error(std::string("cannot read ") + path);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), {});
}

int main(int argc, char** argv) try {
    if (argc < 9) { std::fprintf(stderr, "usage: run_sequence <root> <w> <h> <frames> <reuse_every> <in> <motion> <out>\n"); return 2; }
    const uint32_t width = uint32_t(atoi(argv[2])), height = uint32_t(atoi(argv[3]));
    const float scale = std::getenv("RUN_SEQUENCE_DITTO_SCALE") ? std::strtof(std::getenv("RUN_SEQUENCE_DITTO_SCALE"),nullptr) : 1.f;
    if (!(scale>=.25f && scale<=1.f)) throw std::runtime_error("invalid Ditto scale");
    uint32_t nr_width=std::max(1u,uint32_t(std::lround(width*scale)));
    uint32_t nr_height=std::max(1u,uint32_t(std::lround(height*scale)));
    nr::renodx::Settings spatial_settings;
    spatial_settings.spatial=std::getenv("RUN_SEQUENCE_SPATIAL")!=nullptr;
    spatial_settings.spatial_centre[0]=60.f;spatial_settings.spatial_centre[1]=55.f;
    spatial_settings.spatial_work[0]=72.f;spatial_settings.spatial_work[1]=66.f;
    const auto packed=nr::renodx::spatial_layout(spatial_settings,width,height,nr_width,nr_height);
    if(packed.active) {nr_width=packed.model_w;nr_height=packed.model_h;}
    const int frames = atoi(argv[4]), reuse_every = atoi(argv[5]);
    const char *in_pattern = argv[6], *motion_pattern = argv[7], *out_pattern = argv[8];

    nrvk::Context ctx;
    ctx.create();
    const VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    auto image = ctx.image(width, height, format, true, true, true);
    // After SR the network sees the output while the game supplies render-sized guides.
    const char* after_start = std::getenv("RUN_SEQUENCE_AFTER_START");
    const uint32_t gw = after_start ? width / 2 : width, gh = after_start ? height / 2 : height;
    auto motion_image = ctx.image(gw, gh, VK_FORMAT_R16G16_SFLOAT, true, true, true);
    auto depth_image = ctx.image(gw,gh,VK_FORMAT_R32_SFLOAT,true,true,true);
    auto stage_output = ctx.image(width,height,format,true,true,true);
    VkQueryPool queries{};
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType=VK_QUERY_TYPE_TIMESTAMP;qi.queryCount=4;
    NRVK_CHECK(vkCreateQueryPool(ctx.device,&qi,nullptr,&queries));
    VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(ctx.physical,&properties);

    nr::HostDevice host;
    host.instance = ctx.instance; host.physical = ctx.physical; host.device = ctx.device;
    host.queue = ctx.queue; host.queue_family = ctx.family;
    nr::RuntimeConfig config;
    config.root = argv[1]; config.width = nr_width; config.height = nr_height;
    if (const char* x=std::getenv("RUN_SEQUENCE_LAYERS")) config.layers=std::atoi(x);
    config.colour_format = format;
    // RUN_SEQUENCE_NOREUSE=1 builds the runtime as it was before temporal reuse (direct sampling and storing
    // on), to price what allowing reuse costs the frames that run the network.
    config.reuse = !std::getenv("RUN_SEQUENCE_NOREUSE");
    nr::TemporalConfig temporal;
    temporal.enable = true;
    temporal.shaders = std::string(argv[1]) + "/dlssnr-amd/shaders/temporal";
    config.temporal_clock=std::make_shared<nr::TemporalClock>();
    auto runtime=std::make_unique<nr::Runtime>(host, config, nr::ControlMaskConfig{}, temporal);
    std::printf("network_selected %d experimental %d optimized %d",int(runtime->network()),runtime->small_fp8_optimized(),runtime->silver_aardwold_optimized());
#if NR_INT4
    std::printf(" layers %d int4 %d",runtime->layers(),runtime->int4());
#endif
    std::printf("\n");
    std::printf("network_layers %d legacy_small %d\n",runtime->layers(),runtime->small_fp8_experimental());

    nr::EngineFrame frame;
    frame.colour.image = image.handle; frame.colour.format = format; frame.colour.width = width; frame.colour.height = height;
    frame.colour.before = image.layout; frame.colour.after = image.layout;
    frame.colour.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    frame.motion.image = motion_image.handle; frame.motion.format = VK_FORMAT_R16G16_SFLOAT;
    frame.motion.width = gw; frame.motion.height = gh;
    frame.motion.before = motion_image.layout; frame.motion.after = motion_image.layout;
    frame.motion.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    frame.feature = 1;
    nr::Controls controls;
    controls.reuse_every = reuse_every;
    if (const char* x=std::getenv("RUN_SEQUENCE_REPROJECTION_QUALITY")) controls.temporal.reprojection_quality=std::clamp(std::atoi(x),0,2);
    if (const char* x=std::getenv("RUN_SEQUENCE_RELEASE_MS")) controls.temporal.release_ms=std::clamp(std::atoi(x),0,500);
    if(const char* x=std::getenv("RUN_SEQUENCE_FG_EFFECTS")) {
        auto& t=controls.temporal;
        t.fg_mode=1;
        const int mask=std::atoi(x);
        t.detail_continuity=bool(mask&1);
        t.adaptive_nr_transition=bool(mask&2);
        t.disocclusion_protection=bool(mask&4);
        t.temporal_prediction=bool(mask&8);
        t.background_lighting_cache=bool(mask&16);
        t.motion_compensated_release=bool(mask&32);
        t.dark_region_confidence=bool(mask&64);
        t.bidirectional_motion_validation=bool(mask&128);
        t.temporal_derivative_limiter=bool(mask&256);
        t.adaptive_darkening_limit=bool(mask&512);
        if(const char* s=std::getenv("RUN_SEQUENCE_FG_STRENGTH")) t.fg_strength=std::strtof(s,nullptr);
    }
    if(std::getenv("RUN_SEQUENCE_QUALITY")) {
        auto& t=controls.temporal;
        t.blend_histories=t.motion_refinement=t.multi_scale=true;
        t.depth=0.08f;t.color=0.222f;
    }
    if(const char* x=std::getenv("RUN_SEQUENCE_NETWORK_HISTORY")) controls.temporal.network_history=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_SHADOW_RESIDUAL")) controls.temporal.shadow_residual=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_NOISE_AWARE_HISTORY")) controls.temporal.noise_aware_history=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_DARK_EXPOSURE_GUARD")) controls.temporal.dark_exposure_guard=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_NATIVE_HISTORY_FILTER")) controls.temporal.native_history_filter=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_NATIVE_MOTION_SAMPLING")) controls.temporal.native_motion_sampling=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_NATIVE_DEPTH_SELECTION")) controls.temporal.native_depth_selection=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_FUSED")) controls.temporal.fused_history=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_NETWORK_FAST")) controls.temporal.network_history_fast=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_PRE")) controls.pre_history=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_POST")) controls.history_strength=std::strtof(x,nullptr);
    if(const char* x=std::getenv("RUN_SEQUENCE_HISTORIES")) controls.temporal.history_frames=std::atoi(x);
    if(const char* x=std::getenv("RUN_SEQUENCE_FLOW")) controls.temporal.optical_flow_lite=std::atoi(x)!=0;
    if(const char* x=std::getenv("RUN_SEQUENCE_FLOW_RESOLUTION")) controls.temporal.optical_flow_resolution=std::atoi(x);
    if (std::getenv("RUN_SEQUENCE_RENODX_RANGE")) controls.renodx_extended_range=true;
    if (const char* x=std::getenv("RUN_SEQUENCE_INTENSITY")) controls.intensity=std::strtof(x,nullptr);
    if (const char* x=std::getenv("RUN_SEQUENCE_TONE")) controls.local_tone=std::strtof(x,nullptr);
    if (const char* x=std::getenv("RUN_SEQUENCE_STRUCTURE")) controls.local_structure=std::strtof(x,nullptr);
    if (const char* x=std::getenv("RUN_SEQUENCE_SKIN")) controls.skin_structure=std::strtof(x,nullptr);
    if (const char* x=std::getenv("RUN_SEQUENCE_MASK")) controls.automatic_mask=std::atoi(x)!=0;
    if(std::getenv("RUN_SEQUENCE_CONFIDENCE")) controls.temporal.confidence=true;
    if(std::getenv("RUN_SEQUENCE_NOFILL")) controls.temporal.hole_fill=false;
    const bool use_depth=std::getenv("RUN_SEQUENCE_DEPTH")!=nullptr;
    if(use_depth) {
        frame.depth.image=depth_image.handle;frame.depth.format=depth_image.format;
        frame.depth.width=gw;frame.depth.height=gh;
        frame.depth.before=frame.depth.after=depth_image.layout;
        frame.depth.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        frame.depth_inverted=std::getenv("RUN_SEQUENCE_REVERSE")!=nullptr;
    }
    if (const char* gate = std::getenv("RUN_SEQUENCE_GATE")) controls.reuse_gate = float(atof(gate));

    // RUN_SEQUENCE_ESTIMATOR=1: no motion from the "engine" - the runtime's own estimator finds it from successive
    // frames (record_temporal), which is what a game with no motion vectors gets on the ReShade route.
    const bool estimator = std::getenv("RUN_SEQUENCE_ESTIMATOR") != nullptr;
    std::unique_ptr<nr::renodx::Stage> fast_stage;
    nr::renodx::StageFrame sf{};
    uint32_t scoped_fast_slots=0;
    if (const char* shaders = std::getenv("RUN_SEQUENCE_FAST_SHADERS")) {
        nr::renodx::StageConfig sc{};
        sc.shaders=shaders;sc.width=width;sc.height=height;sc.nr_width=nr_width;sc.nr_height=nr_height;sc.frame_format=format;
        sc.settings=spatial_settings;sc.spatial=packed;
        sc.settings.passes_mode=std::getenv("RUN_SEQUENCE_STAGE_SINGLE")?0:1;sc.settings.fast_method=0;
        if (const char* passes = std::getenv("RUN_SEQUENCE_EXTRAPOLATION")) {
            sc.settings.passes_mode = 1;
            sc.settings.fast_method = 1;
            sc.settings.fast_passes[0] = std::strtof(passes, nullptr);
            sc.settings.fast_halo_limit[0] = std::getenv("RUN_SEQUENCE_HALO_LIMIT") != nullptr;
            sc.settings.fast_fine[0] = 0.f;
        }
        sc.settings.intensity=controls.intensity;
        sc.settings.fast_interleaved_passes=std::getenv("RUN_SEQUENCE_FAST_PASSES")?atoi(std::getenv("RUN_SEQUENCE_FAST_PASSES")):3;
        scoped_fast_slots=sc.settings.fast_interleaved_passes;
        sc.settings.fast_interleaved_preset=std::getenv("RUN_SEQUENCE_FAST_PRESET")?atoi(std::getenv("RUN_SEQUENCE_FAST_PRESET")):1;
        sc.settings.ditto_relight=std::getenv("RUN_SEQUENCE_RELIGHT")!=nullptr;
        sc.settings.ditto_before_nr=std::getenv("RUN_SEQUENCE_RELIGHT_AFTER")==nullptr;
        sc.settings.look_upsample=std::getenv("RUN_SEQUENCE_DITTO_SCALE")?4:1;
        sc.settings.resolution_scale=scale;
        if (const char* x=std::getenv("RUN_SEQUENCE_DITTO_LIGHT")) sc.settings.reconstruction_light=std::strtof(x,nullptr);
        if (const char* x=std::getenv("RUN_SEQUENCE_DITTO_DETAIL")) sc.settings.reconstruction_detail=std::strtof(x,nullptr);
        if (const char* x=std::getenv("RUN_SEQUENCE_DITTO_SHARP")) sc.settings.ditto_sharpness=std::strtof(x,nullptr);
        fast_stage=std::make_unique<nr::renodx::Stage>(host,sc);
        sf.colour=frame.colour;sf.output=frame.colour;sf.output.image=stage_output.handle;sf.output.before=sf.output.after=stage_output.layout;
        sf.motion=frame.motion;sf.depth=frame.depth;sf.depth_inverted=frame.depth_inverted;
        sf.motion_scale_x=sf.motion_scale_y=1.f;
        sf.after_upscale=after_start!=nullptr;sf.jitter_known=true;sf.render_width=gw;sf.render_height=gh;
        sf.temporal_reconstruction=reuse_every>=2&&!std::getenv("RUN_SEQUENCE_FAST_OLD_MOTION");
    }
    bool mixed = false;
    auto record = [&](VkCommandBuffer cmd) {
        mixed = false;
        if (fast_stage) {
            nr::EngineResult r{};sf.reset=frame.reset;
            fast_stage->record(cmd,sf,[&](uint32_t pass,const nr::ColourFrame& input,const nr::ColourFrame& output,bool reset) {
                auto e=frame;e.colour=input;e.target=output;e.feature=pass+1;e.reset=reset;
                if(sf.temporal_reconstruction && fast_stage->facts().interleaved) {
                    e.interleaved_slot=pass;e.interleaved_slots=scoped_fast_slots;
                }
                auto motion=fast_stage->network_motion();
                if (motion.use) {e.motion=motion.motion;e.motion_scale_x=e.motion_scale_y=1.f;e.motion_x=e.motion_y=0;
                    e.motion_texture_width=e.motion.width;e.motion_texture_height=e.motion.height;}
                if (motion.history.image) e.history=motion.history;
                if(motion.depth.image) {e.depth=motion.depth;e.depth_x=e.depth_y=0;}
                auto c=controls;if(motion.raw){c.intensity=1.f;runtime->set_style_grade(false);}
                auto result=runtime->record_engine(cmd,e,c);
                if(motion.raw) runtime->set_style_grade(false);
                r.frame.network_dispatches+=result.frame.network_dispatches;
                r.frame.reused |= result.frame.reused;
                mixed = r.frame.reused && r.frame.network_dispatches != 0;
            });
            return r;
        }
        if (estimator) {
            nr::EngineResult r{};
            r.frame = runtime->record_temporal(cmd, frame.colour, controls, nr::TemporalFrame{frame.reset, frame.feature}).frame;
            return r;
        }
        return runtime->record_engine(cmd, frame, controls);
    };
    // RUN_SEQUENCE_NEWFEATURE=N: from frame N on the host has a new feature (the old one released), as OptiScaler
    // does when a setting changes. Reuse has to carry on with it.
    const int new_feature_at = std::getenv("RUN_SEQUENCE_NEWFEATURE") ? atoi(std::getenv("RUN_SEQUENCE_NEWFEATURE")) : -1;
    std::printf("%5s %8s %6s %6s %9s\n", "frame", "reused", "gated", "disp", "wall_ms");
    // Optional steady-state test. Repeat just the fixture indices, keeping
    // the real frame number for cadence, cuts, resets and output filenames.
    const char* repeat = std::getenv("RUN_SEQUENCE_INPUT_PERIOD");
    const int period = repeat ? std::atoi(repeat) : frames;
    if (period <= 0) throw std::runtime_error("Expected a positive input period");
    const bool measure = std::getenv("RUN_SEQUENCE_BENCH") != nullptr;
    if (measure && std::getenv("RUN_SEQUENCE_HALF_OUT"))
        throw std::runtime_error("RUN_SEQUENCE_BENCH skips readback, incompatible with RUN_SEQUENCE_HALF_OUT");
    for (int i = 0; i < frames; ++i) {
        const int sample = i % period;
        if(const char* period=std::getenv("RUN_SEQUENCE_TEMPORAL_TOGGLE");period&&i>0&&i%std::max(1,atoi(period))==0) {
            controls.temporal.history_frames=3-controls.temporal.history_frames;
            controls.temporal.optical_flow_lite=!controls.temporal.optical_flow_lite;
            controls.temporal.optical_flow_resolution=controls.temporal.optical_flow_resolution==50?25:50;
        }
        if(const char* at=std::getenv("RUN_SEQUENCE_RECREATE");at && i==atoi(at))
            runtime=std::make_unique<nr::Runtime>(host,config,nr::ControlMaskConfig{},temporal);
        const bool new_feature = i == new_feature_at;
        if (new_feature) { runtime->release_feature(frame.feature); frame.feature += 1; }
        const auto rgba = slurp(in_pattern, sample);
        if (rgba.size() != size_t(width) * height * 4) throw std::runtime_error("input is not width x height RGBA8");
        std::vector<uint16_t> half(rgba.size());
        for (size_t k = 0; k < rgba.size(); ++k) half[k] = to_half(float(rgba[k]) / 255.0f);
        ctx.upload(image, half.data(), half.size() * 2);
        std::vector<uint16_t> mv(size_t(gw) * gh * 2, 0);
        if (i > 0) {
            const auto raw = slurp(motion_pattern, sample);
            if (raw.size() != mv.size() * 4) throw std::runtime_error("motion is not width x height x 2 floats");
            const float* f = reinterpret_cast<const float*>(raw.data());
            for (size_t k = 0; k < mv.size(); ++k) mv[k] = to_half(f[k]);
        }
        ctx.upload(motion_image, mv.data(), mv.size() * 2);
        if(use_depth) {
            auto raw=slurp(std::getenv("RUN_SEQUENCE_DEPTH"),sample);
            if(raw.size()!=size_t(gw)*gh*4) throw std::runtime_error("depth extent");
            if(frame.depth_inverted) for(size_t k=0;k<raw.size();k+=4) {
                float d;std::memcpy(&d,raw.data()+k,4);d=1.f-d;std::memcpy(raw.data()+k,&d,4);
            }
            ctx.upload(depth_image,raw.data(),raw.size());
        }
        if(std::getenv("RUN_SEQUENCE_INTERLEAVE")) frame.feature=uint64_t(i%2)+1;
        frame.reset = i == 0 || new_feature;
        if (after_start) {
            const int start = atoi(after_start);
            controls.reuse_every = i >= start ? reuse_every : 1;
            sf.temporal_reconstruction = controls.reuse_every >= 2;
            frame.reset |= i == start;
        }
        if(const char* cut=std::getenv("RUN_SEQUENCE_CUT")) frame.reset|=i==atoi(cut);
        if(std::getenv("RUN_SEQUENCE_FG4")) {
            const auto counts=runtime->temporal_counts();
            for(int fg=0;fg<3;++fg) {
                auto generated=frame;generated.generated=true;
                const auto ignored=runtime->record_engine(VK_NULL_HANDLE,generated,controls);
                if(ignored.frame.applied || ignored.frame.network_dispatches) throw std::runtime_error("FG frame executed NR");
            }
            const auto after=runtime->temporal_counts();
            if(counts.full!=after.full || counts.reconstructed!=after.reconstructed) throw std::runtime_error("FG advanced cadence");
        }
        nr::EngineResult result{};
        const auto begin = std::chrono::steady_clock::now();
        ctx.one_shot([&](VkCommandBuffer cmd) {
            vkCmdResetQueryPool(cmd,queries,0,4);
            vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,queries,0);
            result = record(cmd);
            vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,queries,1);
        });
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        std::printf("%5d %8s %6s %6u %9.3f\n", i, mixed ? "mixed" : result.frame.reused ? "yes" : "no", result.frame.reuse_gated ? "yes" : "no",
                    result.frame.network_dispatches, ms);
        uint64_t times[2]{};
        NRVK_CHECK(vkGetQueryPoolResults(ctx.device,queries,0,2,sizeof(times),times,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT));
        if(std::getenv("RUN_SEQUENCE_NETWORK_HISTORY"))
            std::printf("history frame %d consumed %d\n",i,int(result.history_consumed));
        std::printf("gpu frame %d %.6f ms\n",i,double(times[1]-times[0])*properties.limits.timestampPeriod/1e6);
        if (measure) {
#ifdef __linux__
            // Per DRM client, outside the timestamp interval. Multiple fds
            // may refer to the same client, so never sum their counters.
            if (i == 12 || i == frames - 1) {
                std::error_code ec;
                for (const auto& entry : std::filesystem::directory_iterator("/proc/self/fdinfo", ec)) {
                    std::ifstream fd(entry.path());
                    std::string line;
                    while (std::getline(fd, line))
                        if (line.rfind("drm-resident-vram:", 0) == 0)
                            std::printf("frame %d fd %s %s\n", i, entry.path().filename().c_str(), line.c_str());
                }
            }
#endif
            continue;
        }
        std::vector<uint16_t> out(rgba.size());
        ctx.download(fast_stage?stage_output:image, out.data(), out.size() * 2);
        if (const char* pattern=std::getenv("RUN_SEQUENCE_HALF_OUT")) {
            char raw[1024]; std::snprintf(raw,sizeof raw,pattern,i);
            if (!std::ofstream(raw,std::ios::binary).write(reinterpret_cast<const char*>(out.data()),out.size()*2))
                throw std::runtime_error("cannot write FP16 test output");
        }
        std::vector<uint8_t> bytes(rgba.size());
        for (size_t k = 0; k < out.size(); ++k) {
            const float value=from_half(out[k]);
            if(!std::isfinite(value)) throw std::runtime_error("network output contains NaN or infinity");
            bytes[k] = uint8_t(std::lround(std::fmin(1.0f, std::fmax(0.0f, value)) * 255.0f));
        }
        char path[1024]; std::snprintf(path, sizeof path, out_pattern, i);
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    }
    // RUN_SEQUENCE_LOOP=L: time the sequence back to back, L warm-up loops and L timed ones, with no upload or
    // readback between frames - the way a game submits, so the clocks stay up. Prints the cost of a frame that
    // runs the network, of one that skips it and the average over the loop.
    if (const char* loop = std::getenv("RUN_SEQUENCE_LOOP")) {
        const int loops = std::max(1, atoi(loop));
        double network_ms = 0, skip_ms = 0, total_ms = 0;
        int network_count = 0, skip_count = 0, mixed_count = 0;
        double mixed_ms = 0;
        for (int l = 0; l < 2 * loops; ++l)
            for (int i = 0; i < frames; ++i) {
                frame.reset = false;
                nr::EngineResult result{};
                const auto begin = std::chrono::steady_clock::now();
                ctx.one_shot([&](VkCommandBuffer cmd) { result = record(cmd); });
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
                if (l < loops) continue;
                total_ms += ms;
                if (mixed) { mixed_ms += ms; ++mixed_count; }
                else if (result.frame.reused) { skip_ms += ms; ++skip_count; } else { network_ms += ms; ++network_count; }
            }
        if (mixed_count) std::printf("mixed frames %.3f ms (%d)\n",mixed_ms/mixed_count,mixed_count);
        std::printf("timed %d frames: network frames %.3f ms (%d), skipped frames %.3f ms (%d), average %.3f ms\n",
                    loops * frames, network_count ? network_ms / network_count : 0.0, network_count,
                    skip_count ? skip_ms / skip_count : 0.0, skip_count, total_ms / (loops * frames));
    }
    const auto counts=runtime->temporal_counts();
    std::printf("cadence full %llu reconstructed %llu unexpected %llu\n",(unsigned long long)counts.full,
        (unsigned long long)counts.reconstructed,(unsigned long long)counts.unexpected);
    vkDestroyQueryPool(ctx.device,queries,nullptr);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "error: %s\n", error.what());
    return 1;
}
