#pragma once
#include "nr_temporal_cadence.hpp"
#include "nrvk.hpp"
#include <filesystem>
#include <array>
#include <cstring>

namespace nr {
// Each feature owns its causal history ring. No host-visible buffer, private queue or
// completion wait. The owning Runtime already serializes its command buffers.
struct SeamlessHistory {
    nrvk::Context* ctx{};
    nrvk::Context::Image residual[3]{}, guide[3]{}, projected{};
    nrvk::Context::Image tone[3]{}, target[3]{}, statistics[3]{};
    nrvk::Context::Image engine_motion[3]{}, flow_features{}, flow_field{};
    nrvk::Context::Image projected_tone{}, projected_target{}, projected_statistics{}, fresh_gain{};
    nrvk::Kernel reproject[3], flow_kernel[3];
    VkSampler sampler{};
    nrvk::Context::Image phases[3]{};
    nrvk::Context::Image quality[3]{},refined_motion{};
    static constexpr uint32_t refine=256, global=1024, multiscale=2048;
    uint32_t allocations{};
    bool track_phases=false;
    uint32_t options{}, interval{}, current{};
    bool have{};
    uint32_t history_samples{};
    uint32_t banks=2, valid_frames=0, flow_divisor=2;
    bool pair=false, flow_enabled=false;
    std::array<float,7> settings{};
    TemporalCadence cadence;
    struct Push {
        uint32_t width,height,mode,valid;
        float scale_x,scale_y,depth_tolerance,color_tolerance;
        uint32_t has_depth,reversed_z,fill,visualize,round_u8,age;
        uint32_t reserved{},samples{},padding{},options{};
    };
    static_assert(sizeof(Push)==72&&offsetof(Push,samples)==60);
    struct PairPush {
        uint32_t width,height,mode,valid;
        float scale_x,scale_y,depth_tolerance,color_tolerance;
        uint32_t has_depth,reversed_z,fill,visualize,round_u8,age;
        uint32_t reserved[6]{},samples{},older_valid{},flow_enabled{},flow_divisor{},padding{},options{};
    };
    struct FlowPush {
        uint32_t width,height,mode,valid,divisor;
        float scale_x,scale_y,depth_tolerance,color_tolerance;
        uint32_t has_depth,reversed_z,abi=1;
    };
    static_assert(sizeof(PairPush)==104&&offsetof(PairPush,samples)==80);
    static_assert(sizeof(FlowPush)==48&&offsetof(FlowPush,abi)==44);
    bool matches(int histories,bool flow,int resolution,bool phase=false,uint32_t flags=0) const {
        return allocations==(flags&(refine|global|multiscale))&&track_phases==phase&&banks==(histories>=2?3u:2u)&&flow_enabled==flow&&
               (!flow||flow_divisor==uint32_t(resolution<=25?4:resolution<=50?2:1));
    }
    static void check_extension(const std::filesystem::path& path,uint32_t binding,uint32_t offset) {
        const auto code=nrvk::read_spirv(path.string());bool fields=false,push=false;
        for(size_t i=5;i<code.size();) {
            const uint32_t n=code[i]>>16,op=code[i]&0xffffu;
            if(!n||i+n>code.size()) break;
            if(op==71&&n==4&&code[i+2]==33&&code[i+3]==binding) fields=true;
            if(op==72&&n==5&&code[i+3]==35&&code[i+4]==offset) push=true;
            i+=n;
        }
        if(!fields||!push) throw std::runtime_error("Temporal pair/flow shader ABI mismatch: update the runtime and all runtime adapter folders together: "+path.string());
    }

    static void check_shader(const std::filesystem::path& path) {
        const auto code=nrvk::read_spirv(path.string());bool fields=false,samples=false;
        for(size_t i=5;i<code.size();) {
            const uint32_t n=code[i]>>16,op=code[i]&0xffffu;
            if(!n||i+n>code.size()) break;
            if(op==71&&n==4&&code[i+2]==33&&code[i+3]==23) fields=true;
            if(op==72&&n==5&&code[i+3]==35&&code[i+4]==68) samples=true;
            i+=n;
        }
        if(!fields||!samples) throw std::runtime_error("Residual shader ABI mismatch: replace the runtime and every runtime_seamless.spv together");
    }
    void create(nrvk::Context& c, const std::filesystem::path& shaders,
                nrvk::Context::Image& shown, nrvk::Context::Image& answer,
                nrvk::Context::Image& motion, nrvk::Context::Image& depth,
                int histories=1,bool flow=false,int resolution=50,bool phase=false,uint32_t flags=0) {
        allocations=flags&(refine|global|multiscale);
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
                residual[k]=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,true,false);
                guide[k]=c.image(shown.w,shown.h,VK_FORMAT_R32G32B32A32_SFLOAT,true,false);
                for(auto* field : {&tone[k],&target[k],&statistics[k]}) {
                    *field=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,true,false);
                    vkDestroySampler(c.device,field->sampler,nullptr);field->sampler=VK_NULL_HANDLE;
                    c.transition(*field,VK_IMAGE_LAYOUT_GENERAL);
                }
                vkDestroySampler(c.device,residual[k].sampler,nullptr);residual[k].sampler=VK_NULL_HANDLE;
                vkDestroySampler(c.device,guide[k].sampler,nullptr);guide[k].sampler=VK_NULL_HANDLE;
                c.transition(residual[k],VK_IMAGE_LAYOUT_GENERAL);c.transition(guide[k],VK_IMAGE_LAYOUT_GENERAL);
                if(pair) {
                    engine_motion[k]=c.image(banks==3?shown.w:1,banks==3?shown.h:1,VK_FORMAT_R32G32_SFLOAT,true,false);
                    vkDestroySampler(c.device,engine_motion[k].sampler,nullptr);engine_motion[k].sampler=VK_NULL_HANDLE;
                    c.transition(engine_motion[k],VK_IMAGE_LAYOUT_GENERAL);
                }
            }
            projected=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,false);
            c.transition(projected,VK_IMAGE_LAYOUT_GENERAL);
            for(auto* field : {&projected_tone,&projected_target,&projected_statistics,&fresh_gain}) {
                *field=c.image(shown.w,shown.h,VK_FORMAT_R16G16B16A16_SFLOAT,false);
                c.transition(*field,VK_IMAGE_LAYOUT_GENERAL);
            }
            if(pair) {
                const uint32_t fw=flow?(shown.w+flow_divisor-1)/flow_divisor:1,fh=flow?(shown.h+flow_divisor-1)/flow_divisor:1;
                flow_field=c.image(fw,fh,VK_FORMAT_R32G32B32A32_SFLOAT,true,false);
                vkDestroySampler(c.device,flow_field.sampler,nullptr);flow_field.sampler=VK_NULL_HANDLE;
                c.transition(flow_field,VK_IMAGE_LAYOUT_GENERAL);
                if(flow) {flow_features=c.image(fw,fh,VK_FORMAT_R32G32_SFLOAT,false);c.transition(flow_features,VK_IMAGE_LAYOUT_GENERAL);}
            }
            for(uint32_t k=0;k<banks;++k) {
                const uint32_t next=(k+1)%banks,older=(k+banks-1)%banks;
                auto rs=residual[k],gs=guide[k],ts=tone[k],as=target[k],ss=statistics[k];
                rs.sampler=gs.sampler=ts.sampler=as.sampler=ss.sampler=sampler;
                const auto path=(shaders/(pair?"runtime_seamless_pair.spv":"runtime_seamless.spv")).string();
                std::vector<nrvk::Context::Image*> images{&shown,&answer,&motion,&depth,&rs,&gs,&projected,&residual[next],&guide[next],
                    &ts,&as,&ss,&projected_tone,&projected_target,&projected_statistics,
                    &tone[next],&target[next],&statistics[next],&fresh_gain};
                auto r2=residual[older],g2=guide[older],t2=tone[older],a2=target[older],s2=statistics[older],mv=engine_motion[k],of=flow_field;
                if(pair) {
                    r2.sampler=g2.sampler=t2.sampler=a2.sampler=s2.sampler=mv.sampler=of.sampler=sampler;
                    images.insert(images.end(),{&r2,&g2,&t2,&a2,&s2,&mv,&engine_motion[next],&of});
                }
                images.insert(images.end(),{&phases[k],&phases[next],&quality[k],&quality[next],&refined_motion});
                reproject[k].create(c,path,{},pair?sizeof(PairPush):sizeof(Push),images);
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
    void dispatch(VkCommandBuffer cmd,const nrvk::Kernel& k,const Push& p) {
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.pipeline);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.layout,0,1,&k.set,0,nullptr);
        if(pair) {
            PairPush pp{};std::memcpy(&pp,&p,56);pp.samples=p.samples;pp.options=p.options;
            pp.older_valid=banks==3&&p.valid&&valid_frames>=2;pp.flow_enabled=flow_enabled;pp.flow_divisor=flow_divisor;
            vkCmdPushConstants(cmd,k.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pp),&pp);
        } else vkCmdPushConstants(cmd,k.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Push),&p);
        const uint32_t tile=p.mode==6?32:p.mode==5?16:8;
        vkCmdDispatch(cmd,(p.width+tile-1)/tile,(p.height+tile-1)/tile,1);barrier(cmd);
    }
    void project(VkCommandBuffer cmd,Push p) {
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
        if(p.options&refine) {p.mode=7;dispatch(cmd,reproject[current],p);}
        p.samples=p.valid?history_samples:0;p.mode=0;dispatch(cmd,reproject[current],p);
    }
    void finish(VkCommandBuffer cmd,Push p,bool full) {
        p.samples=p.valid?history_samples:0;
        if(full) {p.mode=4;dispatch(cmd,reproject[current],p);} // fresh log-gain, computed once per model pixel
        p.mode=full?1:2;dispatch(cmd,reproject[current],p);
        if(p.options&multiscale) {p.mode=6;dispatch(cmd,reproject[current],p);}
        if(p.options&(global|multiscale)) {p.mode=5;dispatch(cmd,reproject[current],p);}
        p.mode=3;dispatch(cmd,reproject[current],p); // identical composition on both cadence phases
        history_samples=p.valid?std::min(history_samples+1,3u):1u;
        current=(current+1)%banks;have=true;valid_frames=std::min(valid_frames+1,2u);
    }
    void release() {
        if(!ctx) return;
        for(auto& k:reproject) if(k.device) k.destroy();
        for(auto& k:flow_kernel) if(k.device) k.destroy();
        ctx->destroy(refined_motion);
        for(auto& im:quality) ctx->destroy(im);
        for(auto& im:phases) ctx->destroy(im);
        for(auto& im:residual) ctx->destroy(im);
        for(auto& im:guide) ctx->destroy(im);
        ctx->destroy(projected);
        for(auto* fields : {&tone,&target,&statistics}) for(auto& im:*fields) ctx->destroy(im);
        for(auto* im : {&projected_tone,&projected_target,&projected_statistics,&fresh_gain}) ctx->destroy(*im);
        for(auto& im:engine_motion) ctx->destroy(im);
        ctx->destroy(flow_features);ctx->destroy(flow_field);
        if(sampler) vkDestroySampler(ctx->device,sampler,nullptr);
        sampler=VK_NULL_HANDLE;ctx=nullptr;have=false;history_samples=0;valid_frames=0;current=0;
    }
    ~SeamlessHistory() { release(); }
};
} // namespace nr
