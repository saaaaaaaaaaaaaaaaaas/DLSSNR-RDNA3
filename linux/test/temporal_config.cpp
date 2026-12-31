// Exercise the production parser/writer without a device or a running game.
// Compile with function/data sections and --gc-sections to omit unrelated hosts.
#include "nr_pe_config.cpp"
#include <cassert>
namespace nr::pe { void log(const char*,...) {} }
int main() {
    nr::TemporalSettings t;
    assert(t.release_ms == 100 && t.fg_mode == 2 && t.fg_strength == 1.f);
    assert(t.shadow_residual && t.noise_aware_history && t.dark_exposure_guard);
    assert(t.detail_continuity && t.adaptive_nr_transition && t.disocclusion_protection && t.temporal_prediction);
    assert(t.motion_compensated_release && t.temporal_derivative_limiter && t.adaptive_darkening_limit);
    nr::pe::parse_temporal_key(t,"releasems","901"); assert(t.release_ms==500);
    nr::pe::parse_temporal_key(t,"releasems","-1"); assert(t.release_ms==0);
    assert(t.native_history_filter && t.native_motion_sampling && !t.force_depth_capture && t.native_depth_selection);
#if NR_ARCH_RDNA3
    for (bool enabled : {false, true}) for (bool capture : {false, true}) {
        FILE* f=std::fopen("temporal-roundtrip.ini","w");assert(f);
        std::fprintf(f,"[Temporal]\nEnabled = %d\nForceDepthCapture = %d\n",int(enabled),int(capture));
        std::fclose(f);
        nr::pe::ChainConfig chain;
        assert(nr::pe::read_chain("temporal-roundtrip.ini",chain));
        assert(chain.temporal_active == enabled);
        assert(chain.temporal_depth == (enabled && capture));
    }
    {
        FILE* f=std::fopen("temporal-roundtrip.ini","w");assert(f);
        std::fprintf(f,"[Layer1]\nProcessing = wilsjo2\n");
        std::fclose(f);
        nr::pe::ChainConfig chain;
        assert(nr::pe::read_chain("temporal-roundtrip.ini",chain));
        assert(chain.temporal_active);
        assert(!chain.temporal_depth);
    }
    {
        FILE* f=std::fopen("temporal-roundtrip.ini","w");assert(f);
        std::fprintf(f,"[Temporal]\nEnabled = 0\n[Temporal]\nEnabled = 1\nForceDepthCapture = 1\n");
        std::fclose(f);
        nr::pe::ChainConfig chain;
        assert(nr::pe::read_chain("temporal-roundtrip.ini",chain));
        assert(chain.temporal_active && chain.temporal_depth);
    }
#endif
    assert(t.history_frames==2&&!t.optical_flow_lite&&t.optical_flow_resolution==50);
    for(unsigned mask=0;mask<8192;mask++) for(int histories:{1,2})for(bool flow:{false,true})for(int resolution:{25,50,100}) {
        t.history_frames=histories;t.optical_flow_lite=flow;t.optical_flow_resolution=resolution;
        t.network_history=bool(mask&1);
        t.network_history_fast=bool(mask&2);
        t.fused_history=bool(mask&4);
        t.blend_histories=bool(mask&8);
        t.motion_refinement=bool(mask&16);
        t.multi_scale=bool(mask&32);
        t.shadow_residual=bool(mask&1024);
        t.noise_aware_history=bool(mask&2048);
        t.dark_exposure_guard=bool(mask&4096);
        t.release_ms=mask%501;
        t.fg_mode=mask%3;t.fg_strength=0.75f;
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

        t.native_history_filter=bool(mask&64);
        t.native_motion_sampling=bool(mask&128);
        t.force_depth_capture=bool(mask&256);
        t.native_depth_selection=bool(mask&512);
        FILE* f=std::fopen("temporal-roundtrip.ini","w");assert(f);nr::pe::write_temporal(f,t);std::fclose(f);
        nr::pe::PreprocessConfig parsed;assert(nr::pe::parse_preprocess_file("temporal-roundtrip.ini",parsed));
        assert(parsed.temporal.release_ms==t.release_ms);
        assert(parsed.temporal.fg_mode==t.fg_mode&&parsed.temporal.fg_strength==t.fg_strength);
        assert(parsed.temporal.detail_continuity==t.detail_continuity);
        assert(parsed.temporal.adaptive_nr_transition==t.adaptive_nr_transition);
        assert(parsed.temporal.disocclusion_protection==t.disocclusion_protection);
        assert(parsed.temporal.temporal_prediction==t.temporal_prediction);
        assert(parsed.temporal.background_lighting_cache==t.background_lighting_cache);
        assert(parsed.temporal.motion_compensated_release==t.motion_compensated_release);
        assert(parsed.temporal.dark_region_confidence==t.dark_region_confidence);
        assert(parsed.temporal.bidirectional_motion_validation==t.bidirectional_motion_validation);
        assert(parsed.temporal.temporal_derivative_limiter==t.temporal_derivative_limiter);
        assert(parsed.temporal.adaptive_darkening_limit==t.adaptive_darkening_limit);
        assert(parsed.temporal.blend_histories==t.blend_histories);
        assert(parsed.temporal.motion_refinement==t.motion_refinement);
        assert(parsed.temporal.shadow_residual==t.shadow_residual);
        assert(parsed.temporal.noise_aware_history==t.noise_aware_history);
        assert(parsed.temporal.dark_exposure_guard==t.dark_exposure_guard);
        assert(parsed.temporal.native_history_filter==t.native_history_filter);
        assert(parsed.temporal.native_motion_sampling==t.native_motion_sampling);
        assert(parsed.temporal.force_depth_capture==t.force_depth_capture);
        assert(parsed.temporal.native_depth_selection==t.native_depth_selection);
        assert(parsed.temporal.fused_history==t.fused_history);
        assert(parsed.temporal.network_history_fast==t.network_history_fast);
        assert(parsed.temporal.network_history==t.network_history);
        assert(parsed.temporal.multi_scale==t.multi_scale);
        assert(parsed.temporal.history_frames==histories&&parsed.temporal.optical_flow_lite==flow&&parsed.temporal.optical_flow_resolution==resolution);
    }
    nr::pe::parse_temporal_key(t,"historyframes","-5");assert(t.history_frames==1);
    nr::pe::parse_temporal_key(t,"historyframes","8");assert(t.history_frames==2);
    nr::pe::parse_temporal_key(t,"opticalflowresolution","30");assert(t.optical_flow_resolution==50);
    nr::pe::parse_temporal_key(t,"opticalflowresolution","NaN");assert(t.optical_flow_resolution==50);
    nr::pe::parse_temporal_key(t,"opticalflowlite","yes");assert(t.optical_flow_lite);
    nr::pe::parse_temporal_key(t,"opticalflowlite","false");assert(!t.optical_flow_lite);
    std::remove("temporal-roundtrip.ini");puts("Temporal INI parser/writer: all 98304 combinations and invalid values passed");
}
