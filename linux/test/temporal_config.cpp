// Exercise the production parser/writer without a device or a running game.
// Compile with function/data sections and --gc-sections to omit unrelated hosts.
#include "nr_pe_config.cpp"
#include <cassert>
namespace nr::pe { void log(const char*,...) {} }
int main() {
    nr::TemporalSettings t;
    assert(t.history_frames==2&&!t.optical_flow_lite&&t.optical_flow_resolution==50);
    for(unsigned mask=0;mask<4096;mask++) for(int histories:{1,2})for(bool flow:{false,true})for(int resolution:{25,50,100}) {
        t.history_frames=histories;t.optical_flow_lite=flow;t.optical_flow_resolution=resolution;
        t.adaptive_chroma=bool(mask&1);
        t.hybrid_lighting=bool(mask&2);
        t.phase_correction=bool(mask&4);
        t.adaptive_fill=bool(mask&8);
        t.blend_histories=bool(mask&16);
        t.temporal_detail=bool(mask&32);
        t.reactive_mask=bool(mask&64);
        t.variance_clipping=bool(mask&128);
        t.motion_refinement=bool(mask&256);
        t.detail_recovery=bool(mask&512);
        t.global_phase=bool(mask&1024);
        t.multi_scale=bool(mask&2048);
        FILE* f=std::fopen("temporal-roundtrip.ini","w");assert(f);nr::pe::write_temporal(f,t);std::fclose(f);
        nr::pe::PreprocessConfig parsed;assert(nr::pe::parse_preprocess_file("temporal-roundtrip.ini",parsed));
        assert(parsed.temporal.adaptive_chroma==t.adaptive_chroma);
        assert(parsed.temporal.hybrid_lighting==t.hybrid_lighting);
        assert(parsed.temporal.phase_correction==t.phase_correction);
        assert(parsed.temporal.adaptive_fill==t.adaptive_fill);
        assert(parsed.temporal.blend_histories==t.blend_histories);
        assert(parsed.temporal.temporal_detail==t.temporal_detail);
        assert(parsed.temporal.reactive_mask==t.reactive_mask);
        assert(parsed.temporal.variance_clipping==t.variance_clipping);
        assert(parsed.temporal.motion_refinement==t.motion_refinement);
        assert(parsed.temporal.detail_recovery==t.detail_recovery);
        assert(parsed.temporal.global_phase==t.global_phase);
        assert(parsed.temporal.multi_scale==t.multi_scale);
        assert(parsed.temporal.history_frames==histories&&parsed.temporal.optical_flow_lite==flow&&parsed.temporal.optical_flow_resolution==resolution);
    }
    nr::pe::parse_temporal_key(t,"historyframes","-5");assert(t.history_frames==1);
    nr::pe::parse_temporal_key(t,"historyframes","8");assert(t.history_frames==2);
    nr::pe::parse_temporal_key(t,"opticalflowresolution","30");assert(t.optical_flow_resolution==50);
    nr::pe::parse_temporal_key(t,"opticalflowresolution","NaN");assert(t.optical_flow_resolution==50);
    nr::pe::parse_temporal_key(t,"opticalflowlite","yes");assert(t.optical_flow_lite);
    nr::pe::parse_temporal_key(t,"opticalflowlite","false");assert(!t.optical_flow_lite);
    std::remove("temporal-roundtrip.ini");puts("Temporal INI parser/writer: all 49152 combinations and invalid values passed");
}
