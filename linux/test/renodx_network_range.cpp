// Exercise the actual RenoDX UI metadata, parser and INI round trip under Wine.
#include "nr_pe_config.hpp"
#include "nr_renodx_keys.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

namespace nr::pe { void log(const char*, ...) {} }

int main() {
    using namespace nr;
    pe::RenoDXConfig c;
    for (int i=0;i<renodx_keys::kCount;++i) assert(pe::renodx_field(c,i));
    const char* spatial_keys[]={"nrspatialcompression","nrspatialcenterx","nrspatialcentery","nrspatialworkx","nrspatialworky",
        "nrspatialoffsetx","nrspatialoffsety","nrspatialshiftx","nrspatialshifty","nrspatialupsample"};
    const char* spatial_values[]={"1","63","57","80","75","12","-10","7","-8","1"};
    for(int i=0;i<10;i++) assert(pe::parse_renodx_key(c,spatial_keys[i],spatial_values[i]));
    assert(c.values.spatial && c.values.spatial_centre[0]==63.f && c.values.spatial_centre[1]==57.f);
    assert(c.values.spatial_work[0]==80.f && c.values.spatial_work[1]==75.f);
    assert(c.values.spatial_offset[0]==12.f && c.values.spatial_offset[1]==-10.f);
    assert(c.values.spatial_shift[0]==7.f && c.values.spatial_shift[1]==-8.f && c.values.spatial_upsample==1u);
    assert(pe::parse_renodx_key(c,"nrframereusemode","2"));
    assert(pe::parse_renodx_key(c,"nrframereuseframes","7"));
    assert(pe::parse_renodx_key(c,"nrframereusepacing","0"));
    assert(c.values.frame_reuse_mode==2u && c.values.frame_reuse_frames==7u && !c.values.frame_reuse_pacing);
    assert(!c.values.ditto_relight);
    for (const auto& entry : renodx_keys::kKeys) if (!std::strcmp(entry.name,"NRDittoRelight")) assert(entry.def==0.f);
    const char* names[]={"NRIntensity","NRLocalTone","NRLocalStructure","NRSkinStructure"};
    const char* keys[]={"nrintensity","nrlocaltone","nrlocalstructure","nrskinstructure"};
    for (int k=0;k<4;k++) {
        bool found=false;
        for (const auto& entry : renodx_keys::kKeys) if (!std::strcmp(entry.name,names[k])) {
            assert(entry.hi==4.f);assert(entry.lo==(k==3?-1.f:0.f));found=true;
        }
        assert(found);assert(pe::parse_renodx_key(c,keys[k],"4.00"));
    }
    assert(c.values.intensity==4 && c.values.local_tone==4 && c.values.local_structure==4 && c.values.skin_structure==4);
    assert(c.values.reconstruction_light==1.25f && c.values.reconstruction_detail==1.25f && c.values.ditto_sharpness==1.f);
    const char* adaptive_names[]={"NRReconstructionLight","NRReconstructionDetail","NRDittoSharpness"};
    float* adaptive_fields[]={&c.values.reconstruction_light,&c.values.reconstruction_detail,&c.values.ditto_sharpness};
    for (int k=0;k<3;k++) {
        bool found=false;
        for (int i=0;i<renodx_keys::kCount;i++) if (!std::strcmp(renodx_keys::kKeys[i].name,adaptive_names[k])) {
            assert(pe::renodx_field(c,i)==adaptive_fields[k]);found=true;
        }
        assert(found);
    }
    const char* added_names[]={"NRFrameReuse","NRFastInterleavedDepthDisocclusion","NRPreHistory","NRPostHistory"};
    void* added_fields[]={&c.values.frame_reuse,&c.values.fast_interleaved_depth_disocclusion,&c.values.pre_history,&c.values.post_history};
    for (int k=0;k<4;k++) {
        bool found=false;
        for (int i=0;i<renodx_keys::kCount;i++) if (!std::strcmp(renodx_keys::kKeys[i].name,added_names[k])) {
            assert(pe::renodx_field(c,i)==added_fields[k]);found=true;
        }
        assert(found);
    }
    assert(pe::parse_renodx_key(c,"nrreconstructionlight","1.50"));
    assert(pe::parse_renodx_key(c,"nrreconstructiondetail","1.75"));
    assert(pe::parse_renodx_key(c,"nrdittosharpness","0.25"));
    FILE* f=std::fopen("renodx-range-roundtrip.ini","wb");assert(f);pe::write_renodx(f,c);std::fclose(f);
    pe::RenoDXConfig saved;assert(pe::read_renodx("renodx-range-roundtrip.ini",saved));
    assert(saved.values.spatial && saved.values.spatial_centre[0]==63.f && saved.values.spatial_offset[1]==-10.f);
    assert(saved.values.frame_reuse_mode==2u && saved.values.frame_reuse_frames==7u && !saved.values.frame_reuse_pacing);
    assert(saved.values.intensity==4 && saved.values.local_tone==4 && saved.values.local_structure==4 && saved.values.skin_structure==4);
    assert(saved.values.reconstruction_light==1.5f && saved.values.reconstruction_detail==1.75f && saved.values.ditto_sharpness==.25f);
    assert(!saved.values.ditto_relight);
    assert(pe::parse_renodx_key(saved,"nrdittorelight","1"));
    assert(saved.values.ditto_relight);
    for (int k=0;k<4;k++) assert(pe::parse_renodx_key(c,keys[k],"4.01"));
    assert(c.values.intensity==1 && c.values.local_tone==1 && c.values.local_structure==1 && c.values.skin_structure==-1);
    assert(pe::parse_renodx_key(c,"nrskinstructure","-1"));assert(c.values.skin_structure==-1);
    std::remove("renodx-range-roundtrip.ini");
    std::puts("RenoDX Network metadata, parser and INI round trip: PASS");
}
