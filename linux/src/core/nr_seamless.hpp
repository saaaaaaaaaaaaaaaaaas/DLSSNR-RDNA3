#pragma once
#include "nr_temporal_cadence.hpp"
#include "nrvk.hpp"
#include <filesystem>
#include <array>
#include <map>
#include <memory>
#include <tuple>
#include <cstring>
#include <chrono>
#include <cmath>

namespace nr {
// Each feature owns its causal history ring. No host-visible buffer, private queue or
// completion wait. The owning Runtime already serializes its command buffers.
struct SeamlessHistory {
    // The host serializes the scratch arena of a Runtime, including
    // successive Interleaved slots. Keep scratch alive through retirement
    // of the last descriptor set referring to it, even across slot resets.
    struct Scratch {
        nrvk::Context* ctx{};
        nrvk::Context::Image images[4]{};
        ~Scratch() { if(ctx) for(auto& im:images) ctx->destroy(im); }
    };
    std::shared_ptr<Scratch> scratch;
    nrvk::Context* ctx{};
    nrvk::Context::Image residual[2]{}, guide[3]{}, projected{};
    nrvk::Context::Image tone[2]{}, target[2]{}, statistics[2]{};
    nrvk::Context::Image engine_motion{}, flow_features{}, flow_field{};
    nrvk::Context::Image projected_tone{}, projected_target{}, projected_statistics{}, fresh_gain{};
    nrvk::Kernel reproject[6], flow_kernel[3];
    VkSampler sampler{};
    nrvk::Context::Image phases[3]{};
    nrvk::Context::Image quality[3]{},refined_motion{};
    static constexpr uint32_t refine=256, global=1024, multiscale=2048;
    static constexpr uint32_t native_filter=1u<<15, native_depth=1u<<16, native_motion=1u<<17, capture_depth=1u<<18;
    static constexpr uint32_t network=4096, fast=8192, fused=16384;
    nrvk::Kernel combined[6];
    VkSampler linear{};
    // Immutable sets per guide bank and native history slot pair.
    struct Bindings { nrvk::Kernel project, pre, post; };
    std::map<std::tuple<uint32_t,uint32_t,uint32_t>,Bindings> bindings;
    void clear_bindings(std::vector<VkDescriptorPool>* retired=nullptr) {
        for(auto& item:bindings) {
            auto& b=item.second;
            for(auto* k:{&b.project,&b.pre,&b.post}) if(k->pool) {
                if(retired) retired->push_back(k->pool);
                else k->destroy();
            }
        }
        bindings.clear();
    }
    nrvk::Context::Image anchor{}, paths[2]{};
    nrvk::Kernel transport[3][2];
    bool anchored=false;
    uint32_t links=0;
    struct NetworkPush {
        uint32_t width,height,full,first;
        float sx,sy,depth,color;
        uint32_t has_depth,reversed_z,refine_motion,options;
    };
    static_assert(sizeof(NetworkPush)==48);
    uint32_t allocations{};
    bool track_phases=false;
    uint32_t stability{}, options{}, interval{}, current{}, rotation{}, idle_frames{};
    // Guide rotation has period three. The older lighting fields have their
    // last reader in project(), before the update dispatch writes that bank.
    // Motion is replaced only in compose after all previous-motion reads.
    uint32_t lighting_bank() const { return rotation & 1u; }
    uint32_t rotations() const { return banks == 3 ? 6u : 2u; }
    bool have{};
    uint32_t history_samples{};
    uint32_t banks=2, valid_frames=0, flow_divisor=2;
    bool pair=false, flow_enabled=false;
    std::array<float,9> settings{};
    TemporalCadence cadence;
    using Clock = std::chrono::steady_clock;
    // A runtime records each real frame, but a slot may run only every
    // eighth frame. Remove pauses from the shared clock before timing slots.
    struct Timeline {
        Clock::time_point previous{}, logical{};
        Clock::time_point advance(Clock::time_point now) {
            if(previous==Clock::time_point{}) logical=now;
            else {
                double ms=std::chrono::duration<double,std::milli>(now-previous).count();
                // Preserve normal frame times and approach 1/15 s monotonically.
                constexpr double span=1000./15.-40.;
                if(ms>40.) ms=40.-span*std::expm1(-(ms-40.)/span);
                logical+=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double,std::milli>(ms));
            }
            previous=now;
            return logical;
        }
    };
    Clock::time_point last_real{};
    float release_step(int ms, Clock::time_point now) {
        const auto previous = last_real;
        last_real = now;
        if (ms <= 0 || previous == Clock::time_point{}) return 0.f;
        double dt = std::chrono::duration<double, std::milli>(now - previous).count();
        return float(-std::expm1(-2.302585092994046 * std::max(0.001, dt) / ms));
    }
    struct Push {
        uint32_t width,height,mode,valid;
        float scale_x,scale_y,depth_tolerance,color_tolerance;
        uint32_t has_depth,reversed_z,fill,visualize,round_u8,age;
        float release_alpha{};
        uint32_t samples{},padding{},options{};
    };
    static_assert(sizeof(Push)==72&&offsetof(Push,samples)==60);
    struct PairPush {
        uint32_t width,height,mode,valid;
        float scale_x,scale_y,depth_tolerance,color_tolerance;
        uint32_t has_depth,reversed_z,fill,visualize,round_u8,age;
        float release_alpha{};
        uint32_t reserved[5]{},samples{},older_valid{},flow_enabled{},flow_divisor{},padding{},options{};
    };
    struct FlowPush {
        uint32_t width,height,mode,valid,divisor;
        float scale_x,scale_y,depth_tolerance,color_tolerance;
        uint32_t has_depth,reversed_z,abi=1;
    };
    static_assert(sizeof(PairPush)==104&&offsetof(PairPush,samples)==80);
    static_assert(sizeof(FlowPush)==48&&offsetof(FlowPush,abi)==44);
    bool matches(int histories,bool flow,int resolution,bool phase=false,uint32_t flags=0) const {
        return allocations==(flags&(refine|global|multiscale|network|fast|fused))&&track_phases==phase&&banks==(histories>=2?3u:2u)&&flow_enabled==flow&&
               (!flow||flow_divisor==uint32_t(resolution<=25?4:resolution<=50?2:1));
    }
    static void check_extension(const std::filesystem::path& path,uint32_t binding,uint32_t offset) {
        const auto code=nrvk::read_spirv(path.string());
        uint64_t seen = 0;
        const uint64_t required = (uint64_t(1) << (binding+1)) - 1;
        uint32_t offsets=0;
        for(size_t i=5;i<code.size();) {
            const uint32_t n=code[i]>>16,op=code[i]&0xffffu;
            if(!n||i+n>code.size()) break;
            if(op==71&&n==4&&code[i+2]==33) {
                const auto b=code[i+3];
                if(b>binding || (seen & (uint64_t(1)<<b)))
                    throw std::runtime_error("Unexpected Temporal binding: "+path.string());
                seen |= uint64_t(1)<<b;
            }
            if(op==71&&n==4&&code[i+2]==34&&code[i+3]!=0)
                throw std::runtime_error("Unexpected Temporal descriptor set: "+path.string());
            if(op==72&&n==5&&code[i+3]==35&&code[i+4]<128&&code[i+4]%4==0)
                offsets|=1u<<(code[i+4]/4);
            i+=n;
        }
        const bool fields=seen==required;
        auto has=[&](unsigned byte){return (offsets & (1u<<(byte/4)))!=0;};
        if(binding==23) {
            if(!fields||!has(56)||!has(60)||!has(64)||!has(68))
                throw std::runtime_error("Residual shader ABI mismatch: replace the runtime and every runtime_seamless.spv together");
            return;
        }
        const bool pair_ok=has(56)&&has(64)&&has(72)&&has(80)&&has(100);
        if(!fields||!has(offset)||((binding==31||binding==33)&&!pair_ok))
            throw std::runtime_error("Temporal pair/flow shader ABI mismatch: update the runtime and all runtime adapter folders together: "+path.string());
    }
    static void check_shader(const std::filesystem::path& path) {
        check_extension(path,23,68);
    }
    void create(nrvk::Context& c, const std::filesystem::path& shaders,
                nrvk::Context::Image& shown, nrvk::Context::Image& answer,
                nrvk::Context::Image& motion, nrvk::Context::Image& depth,
                int histories=1,bool flow=false,int resolution=50,bool phase=false,uint32_t flags=0, std::weak_ptr<Scratch>* pool=nullptr) {
        allocations=flags&(refine|global|multiscale|network|fast|fused);
        track_phases=phase;
        check_shader(shaders/"runtime_seamless.spv");
        banks=histories>=2?3:2;flow_enabled=flow;pair=banks==3||flow;
        flow_divisor=resolution<=25?4:resolution<=50?2:1;
        if(pair) check_extension(shaders/"runtime_seamless_pair.spv",31,100);
        if(flow) check_extension(shaders/"runtime_flow_lite.spv",5,44);
        ctx=&c;
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter=si.minFilter=VK_FILTER_NEAREST;
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        // Construction during recording queues transitions in that same command
        // buffer. It must not submit/wait on a queue containing the game frame.
        const bool deferred=c.defer_transitions; c.defer_transitions=true;
        const size_t pending=c.pending.size();
        try {
            NRVK_CHECK(vkCreateSampler(c.device,&si,nullptr,&sampler));
            refined_motion=c.image(flags&refine?shown.w:1,flags&refine?shown.h:1,VK_FORMAT_R32G32_SFLOAT,false);
            c.transition(refined_motion,VK_IMAGE_LAYOUT_GENERAL);
            // Pack half-resolution planes two per row. The quarter bands use
            // the upper left of their own planes, with no cross-plane filtering.
            if(flags&fast) {
                if(banks!=3) throw std::logic_error("Fast history requires three guide banks");
                check_extension(shaders/"runtime_network_history_fast.spv",7,40);
                if(flags&fused) {
                    check_extension(shaders/"runtime_seamless_fused.spv",33,96);
                    si.magFilter=si.minFilter=VK_FILTER_LINEAR;
                    NRVK_CHECK(vkCreateSampler(c.device,&si,nullptr,&linear));
                }
            } else if(flags&network) {
                check_extension(shaders/"runtime_network_history.spv",7,40);
                anchor=c.image(shown.w,shown.h,VK_FORMAT_R32G32B32A32_SFLOAT,true,false);
                vkDestroySampler(c.device,anchor.sampler,nullptr);
                anchor.sampler=VK_NULL_HANDLE;
                si.magFilter=si.minFilter=VK_FILTER_LINEAR;
                NRVK_CHECK(vkCreateSampler(c.device,&si,nullptr,&anchor.sampler));
                c.transition(anchor,VK_IMAGE_LAYOUT_GENERAL);
                for(auto& im:paths) {
                    im=c.image(shown.w,shown.h,VK_FORMAT_R32G32B32A32_SFLOAT,true,false);
                    c.transition(im,VK_IMAGE_LAYOUT_GENERAL);
                }
            }
            const uint32_t planes=(flags&global?5:0)+(flags&multiscale?4:0);
            for(uint32_t k=0;k<banks;++k) {
                quality[k]=c.image(planes?2*((shown.w+1)/2):1,planes?((planes+1)/2)*((shown.h+1)/2):1,
                                   VK_FORMAT_R16G16B16A16_SFLOAT,false);
                c.transition(quality[k],VK_IMAGE_LAYOUT_GENERAL);
                // Both usages are required: storage when written, sampled by
                // the next frame. Keep the owning view sampler-free so writes
                // bind as storage; the read aliases use the shared sampler.
                // Keep the same descriptor layout with correction disabled.
                phases[k]=c.image(phase?shown.w:1,phase?shown.h:1,VK_FORMAT_R16G16B16A16_SFLOAT,false);
                c.transition(phases[k],VK_IMAGE_LAYOUT_GENERAL);
                guide[k]=c.image(shown.w,shown.h,VK_FORMAT_R32G32B32A32_SFLOAT,true,false);
                vkDestroySampler(c.device,guide[k].sampler,nullptr);guide[k].sampler=VK_NULL_HANDLE;
                c.transition(guide[k],VK_IMAGE_LAYOUT_GENERAL);
                if(k>=2) continue;
                residual[k]=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,true,false);
                for(auto* field : {&tone[k],&target[k],&statistics[k]}) {
                    *field=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,true,false);
                    vkDestroySampler(c.device,field->sampler,nullptr);field->sampler=VK_NULL_HANDLE;
                    c.transition(*field,VK_IMAGE_LAYOUT_GENERAL);
                }
                vkDestroySampler(c.device,residual[k].sampler,nullptr);residual[k].sampler=VK_NULL_HANDLE;
                c.transition(residual[k],VK_IMAGE_LAYOUT_GENERAL);
                if(pair && k==0) {
                    engine_motion=c.image(banks==3?shown.w:1,banks==3?shown.h:1,VK_FORMAT_R32G32_SFLOAT,true,false);
                    vkDestroySampler(c.device,engine_motion.sampler,nullptr);engine_motion.sampler=VK_NULL_HANDLE;
                    c.transition(engine_motion,VK_IMAGE_LAYOUT_GENERAL);
                }
            }
            if(pool) scratch=pool->lock();
            if(!scratch) {
                scratch=std::make_shared<Scratch>();
                scratch->ctx=&c;
                for(auto& im:scratch->images) {
                    // Fresh gain can also be sampled by fused history.
                    const bool sampled=&im==&scratch->images[3];
                    im=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,sampled,false);
                    if(sampled) { vkDestroySampler(c.device,im.sampler,nullptr); im.sampler=VK_NULL_HANDLE; }
                    c.transition(im,VK_IMAGE_LAYOUT_GENERAL);
                }
                if(pool) *pool=scratch;
            }
            projected=scratch->images[0]; projected_tone=scratch->images[1];
            projected_statistics=scratch->images[2]; fresh_gain=scratch->images[3];
            if(!pair) {
                projected_target=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,false);
                c.transition(projected_target,VK_IMAGE_LAYOUT_GENERAL);
            }
            if(pair) {
                const uint32_t fw=flow?(shown.w+flow_divisor-1)/flow_divisor:1,fh=flow?(shown.h+flow_divisor-1)/flow_divisor:1;
                flow_field=c.image(fw,fh,VK_FORMAT_R32G32B32A32_SFLOAT,true,false);
                vkDestroySampler(c.device,flow_field.sampler,nullptr);flow_field.sampler=VK_NULL_HANDLE;
                c.transition(flow_field,VK_IMAGE_LAYOUT_GENERAL);
                if(flow) {flow_features=c.image(fw,fh,VK_FORMAT_R32G32_SFLOAT,false);c.transition(flow_features,VK_IMAGE_LAYOUT_GENERAL);}
            }
            for(uint32_t r=0;r<rotations();++r) {
                const uint32_t k=r%banks, read=r&1u, write=read^1u;
                const uint32_t next=(k+1)%banks,older=(k+banks-1)%banks;
                auto rs=residual[read],gs=guide[k],ts=tone[read],as=target[read],ss=statistics[read];
                rs.sampler=gs.sampler=ts.sampler=as.sampler=ss.sampler=sampler;
                const auto path=(shaders/(pair?"runtime_seamless_pair.spv":"runtime_seamless.spv")).string();
                std::vector<nrvk::Context::Image*> images{&shown,&answer,&motion,&depth,&rs,&gs,&projected,&residual[write],&guide[next],
                    &ts,&as,&ss,&projected_tone,pair?&fresh_gain:&projected_target,&projected_statistics,
                    &tone[write],&target[write],&statistics[write],&fresh_gain};
                auto r2=residual[write],g2=guide[older],t2=tone[write],a2=target[write],s2=statistics[write],mv=engine_motion,of=flow_field;
                if(pair) {
                    r2.sampler=g2.sampler=t2.sampler=a2.sampler=s2.sampler=mv.sampler=of.sampler=sampler;
                    images.insert(images.end(),{&r2,&g2,&t2,&a2,&s2,&mv,&engine_motion,&of});
                }
                images.insert(images.end(),{&phases[k],&phases[next],&quality[k],&quality[next],&refined_motion});
                reproject[r].create(c,path,{},pair?sizeof(PairPush):sizeof(Push),images);
                if(flags&fused) {
                    auto source=answer;source.sampler=linear;
                    images.insert(images.end(),{&guide[older],&source});
                    combined[r].create(c,(shaders/"runtime_seamless_fused.spv").string(),{},sizeof(PairPush),images);
                }
                if(r>=banks) continue; // transport and flow only rotate with guide
                // After reproject(), older has no more readers. At the next
                // evaluation older becomes next, read here before finish()
                // replaces next with the new colour/depth guide. The two
                // live guides and the carried path never alias.
                if(flags&fast) {
                    transport[k][0].create(c,(shaders/"runtime_network_history_fast.spv").string(),{},sizeof(NetworkPush),
                        {&shown,&depth,&motion,&refined_motion,&gs,&guide[next],&guide[older],&rs});
                } else if(flags&network) for(unsigned j=0;j<2;++j) {
                    auto src=paths[j],dst=paths[j^1];
                    src.sampler=dst.sampler=VK_NULL_HANDLE;
                    transport[k][j].create(c,(shaders/"runtime_network_history.spv").string(),{},sizeof(NetworkPush),
                        {&shown,&depth,&motion,&refined_motion,&gs,&src,&dst,&anchor});
                }
                if(flow) flow_kernel[k].create(c,(shaders/"runtime_flow_lite.spv").string(),{},sizeof(FlowPush),
                                              {&shown,&gs,&motion,&depth,&flow_features,&flow_field});
            }
        } catch(...) {
            c.defer_transitions=deferred;
            c.pending.resize(pending);
            release(); // a later real frame can retry; never keep partial sets
            throw;
        }
        c.defer_transitions=deferred;
    }
    static void barrier(VkCommandBuffer cmd) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&b,0,nullptr,0,nullptr);
    }
    void dispatch(VkCommandBuffer cmd,const nrvk::Kernel& k,const Push& p,bool full_projection=false) {
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.pipeline);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.layout,0,1,&k.set,0,nullptr);
        if(pair) {
            PairPush pp{};std::memcpy(&pp,&p,60);pp.samples=p.samples;pp.options=p.options;pp.padding=p.padding;
            pp.reserved[3]=full_projection; // offset 72, projected target aliases fresh gain
            pp.reserved[1]=stability; // offset 64 in both layouts
            pp.older_valid=banks==3&&p.valid&&valid_frames>=2;pp.flow_enabled=flow_enabled;pp.flow_divisor=flow_divisor;
            vkCmdPushConstants(cmd,k.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pp),&pp);
        } else {
            Push single=p;
            single.padding=stability; // transport is exclusive to the pair layout
            vkCmdPushConstants(cmd,k.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(single),&single);
        }
        const uint32_t tile=p.mode==6?32:p.mode==5?16:8;
        vkCmdDispatch(cmd,(p.width+tile-1)/tile,(p.height+tile-1)/tile,1);barrier(cmd);
    }
    void project(VkCommandBuffer cmd,Push p,bool full) {
        if(!ctx->pending.empty()) {
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,uint32_t(ctx->pending.size()),ctx->pending.data());
            ctx->pending.clear();
        }
        if(!p.valid) valid_frames=0;
        if(flow_enabled) {
            const auto& k=flow_kernel[current];
            FlowPush fp{p.width,p.height,0,p.valid,flow_divisor,p.scale_x,p.scale_y,
                        p.depth_tolerance,p.color_tolerance,p.has_depth,p.reversed_z,1};
            vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.pipeline);
            vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.layout,0,1,&k.set,0,nullptr);
            for(uint32_t mode=0;mode<2;++mode) {
                fp.mode=mode;vkCmdPushConstants(cmd,k.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(fp),&fp);
                vkCmdDispatch(cmd,(flow_field.w+7)/8,(flow_field.h+7)/8,1);barrier(cmd);
            }
        }
        if(p.options&refine) {p.mode=7;dispatch(cmd,reproject[rotation],p);}
        p.samples=p.valid?history_samples:0;p.mode=0;dispatch(cmd,p.padding && full?combined[rotation]:reproject[rotation],p,full);
    }
    // On a full frame the normal path copies the projection back to the
    // native read slot. Fast sets read the recycled guide directly. Stage
    // FP16 in the idle answer image to preserve FP32 texture filtering.
    void project_network(VkCommandBuffer cmd,const Push& p,bool full,nrvk::Context::Image& history,
                         Bindings* bound,nrvk::Context::Image& scratch) {
        auto transfer=[&](const auto& src,const auto& dst) {
            auto sync=[&](VkPipelineStageFlags from,VkAccessFlags a,VkPipelineStageFlags to,VkAccessFlags b) {
                VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                m.srcAccessMask=a;m.dstAccessMask=b;
                vkCmdPipelineBarrier(cmd,from,to,0,1,&m,0,nullptr,0,nullptr);
            };
            constexpr auto rw=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
            const auto stage=nrvk::compute_only_recording()?VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT:VK_PIPELINE_STAGE_TRANSFER_BIT;
            const auto tx=nrvk::compute_only_recording()?VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT:
                                                        VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
            sync(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,rw,stage,tx);
            VkImageBlit region{};
            region.srcSubresource=region.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            region.srcOffsets[1]=region.dstOffsets[1]={int32_t(p.width),int32_t(p.height),1};
            if(!nrvk::blit(ctx->physical,ctx->device,cmd,src.handle,src.format,VK_IMAGE_LAYOUT_GENERAL,
                       dst.handle,dst.format,VK_IMAGE_LAYOUT_GENERAL,1,&region,VK_FILTER_NEAREST))
                throw std::runtime_error("NetworkHistory image transfer failed");
            sync(stage,tx,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,rw);
        };
        if(full && !(allocations&fast)) transfer(history,anchor);
        if(bound && history.format==VK_FORMAT_R16G16B16A16_SFLOAT) transfer(history,scratch);
        if(p.padding) {
            if(!full) ++links;
            return;
        }
        unsigned j=links&1u;
        const auto& k=bound?bound->project:transport[current][allocations&fast?0:j];
        NetworkPush push{p.width,p.height,uint32_t(full),uint32_t(links==0),p.scale_x,p.scale_y,
                         p.depth_tolerance,p.color_tolerance,p.has_depth,p.reversed_z,uint32_t(bool(p.options&refine)),p.options};
        if(bound && history.format==VK_FORMAT_R16G16B16A16_SFLOAT) push.full=2;
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.pipeline);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.layout,0,1,&k.set,0,nullptr);
        vkCmdPushConstants(cmd,k.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),&push);
        vkCmdDispatch(cmd,(p.width+7)/8,(p.height+7)/8,1);
        barrier(cmd);
        if(!full) ++links;
        else if(!bound) transfer(paths[j^1],history);
    }
    void finish(VkCommandBuffer cmd,Push p,bool full) {
        if(full) {anchored=bool(p.options&network);links=0;}
        p.samples=p.valid?history_samples:0;
        if(full) {p.mode=4;dispatch(cmd,reproject[rotation],p);} // fresh log-gain, computed once per model pixel
        const auto& update=(!full && p.padding)?combined[rotation]:reproject[rotation];
        p.mode=full?1:2;dispatch(cmd,update,p);
        if(p.options&multiscale) {p.mode=6;dispatch(cmd,reproject[rotation],p);}
        if(p.options&(global|multiscale)) {p.mode=5;dispatch(cmd,reproject[rotation],p);}
        p.mode=3;dispatch(cmd,update,p); // identical composition on both cadence phases
        history_samples=p.valid?std::min(history_samples+1,3u):1u;
        rotation=(rotation+1)%rotations();current=rotation%banks;have=true;valid_frames=std::min(valid_frames+1,2u);
    }
    void release() {
        last_real={}; idle_frames=0;
        if(!ctx) return;
        clear_bindings();
        for(auto& k:combined) if(k.device) k.destroy();
        if(linear) vkDestroySampler(ctx->device,linear,nullptr);
        linear=VK_NULL_HANDLE;
        for(auto& pair:transport) for(auto& k:pair) if(k.device) k.destroy();
        for(auto& im:paths) ctx->destroy(im);
        ctx->destroy(anchor);anchored=false;links=0;
        for(auto& k:reproject) if(k.device) k.destroy();
        for(auto& k:flow_kernel) if(k.device) k.destroy();
        ctx->destroy(refined_motion);
        for(auto& im:quality) ctx->destroy(im);
        for(auto& im:phases) ctx->destroy(im);
        for(auto& im:residual) ctx->destroy(im);
        for(auto& im:guide) ctx->destroy(im);
        projected={}; projected_tone={}; projected_statistics={}; fresh_gain={};
        scratch.reset();
        for(auto* fields : {&tone,&target,&statistics}) for(auto& im:*fields) ctx->destroy(im);
        ctx->destroy(projected_target);
        ctx->destroy(engine_motion);
        ctx->destroy(flow_features);ctx->destroy(flow_field);
        if(sampler) vkDestroySampler(ctx->device,sampler,nullptr);
        sampler=VK_NULL_HANDLE;ctx=nullptr;have=false;history_samples=0;valid_frames=0;current=rotation=0;
    }
    ~SeamlessHistory() { release(); }
};
} // namespace nr
