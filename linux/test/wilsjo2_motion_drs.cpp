// Standalone CPU test. Link this file alone, without the Vulkan Stage
// implementation.
#include "nr_temporal_cadence.hpp"
#include "nr_wilsjo2_flow.hpp"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace nr::wilsjo2;

namespace {
int g_stage_records = 0;
int g_stage_il_records = 0;
} // namespace

struct Mock : FlowIo {
  int made = 0, freed = 0;
  bool temporal_on = true;
  bool compose = true;
  bool stage_ready = true;
  bool il_programs = true;
  int ensure_calls = 0;
  bool lazy_pass = false;
  int net_rc = 0;
  int fail_on_call = -1; // if >= 0, return fail_on_rc on this 0-based call index
  int fail_on_rc = 0;
  int run_begins = 0, run_ends = 0, outer_aborts = 0;
  bool outer_open = false;
  Stage dummy_stage{nr::HostDevice{}, ""};
  std::vector<bool> created;
  std::vector<NetCall> calls;
  std::vector<std::string> logs;
  std::vector<std::pair<void *, Access>> pending_uses;
  bool in_passes = false;
  bool saw_conflicting_use = false;
  bool saw_duplicate_il_use = false;
  bool saw_dual_bound_write = false;
  void *ring0_ptr = nullptr;

  Surf make(Fmt, uint32_t, uint32_t, bool) override {
    return {reinterpret_cast<void *>(uintptr_t(++made))};
  }
  void retire(Surf &x) override {
    if (x)
      ++freed;
    x = {};
  }
  bool sized() const override { return true; }
  bool temporal_active() const override { return temporal_on; }
  bool compose_slot_motion() const override { return temporal_on && compose; }
  bool has(Mode) const override { return stage_ready; }
  bool has_fast() const override { return !stage_ready || il_programs; }
  bool has_il() const override { return !stage_ready || il_programs; }
  bool stage_made() const override { return stage_ready; }
  bool ensure_stage() override {
    ++ensure_calls;
    stage_ready = true;
    return true;
  }
  void passes_begin(const FlowFacts &) override {
    in_passes = true;
    pending_uses.clear();
  }
  void passes_end() override {
    in_passes = false;
    pending_uses.clear();
  }
  void use(Surf s, Access a) override {
    if (!s)
      return;
    for (const auto &p : pending_uses) {
      if (p.first == s.h) {
        if (p.second != a)
          saw_conflicting_use = true;
        if (in_passes)
          saw_duplicate_il_use = true;
      }
    }
    if (ring0_ptr && s.h == ring0_ptr && a == Access::kWrite)
      saw_dual_bound_write = true;
    pending_uses.push_back({s.h, a});
  }
  bool record(const Recorder &fn) override {
    pending_uses.clear();
    if (!stage_ready)
      return false;
    const ImageOf image_of = [](Surf s) {
      Image im;
      if (!s)
        return im;
      im.image = reinterpret_cast<VkImage>(s.h);
      im.format = VK_FORMAT_R16G16B16A16_SFLOAT;
      im.width = 1280;
      im.height = 720;
      im.layout = VK_IMAGE_LAYOUT_GENERAL;
      return im;
    };
    return fn(VK_NULL_HANDLE, dummy_stage, image_of);
  }
  bool stage_failed() const override { return false; }
  PassReady pass(uint32_t k, const PassControls &, uint32_t, uint32_t) override {
    if (!lazy_pass)
      return PassReady::kReady;
    if (created.size() <= k)
      created.resize(k + 1, false);
    if (created[k])
      return PassReady::kReady;
    created[k] = true;
    return PassReady::kMade;
  }
  void release_passes(size_t from) override {
    if (created.size() > from)
      created.resize(from);
  }
  int network(const NetCall &c) override {
    pending_uses.clear();
    const int idx = int(calls.size());
    calls.push_back(c);
    if (fail_on_call >= 0 && idx == fail_on_call)
      return fail_on_rc;
    return net_rc;
  }
  void run_begin(VkCommandBuffer, const Image &, bool) override {
    ++run_begins;
    outer_open = true;
  }
  void run_end(VkCommandBuffer, const Image &) override {
    ++run_ends;
    outer_open = false;
  }
  void finish() override {
    if (outer_open) {
      ++outer_aborts;
      outer_open = false;
    }
  }
  void say(const char *t) override { logs.emplace_back(t ? t : ""); }
};

static FlowFrame make_frame() {
  FlowFrame f;
  f.target = {reinterpret_cast<void *>(uintptr_t(0x1001))};
  f.depth = {reinterpret_cast<void *>(uintptr_t(0x1002))};
  f.motion = {reinterpret_cast<void *>(uintptr_t(0x1003))};
  f.width = 1280;
  f.height = 720;
  f.cap_w = 1920;
  f.cap_h = 1080;
  f.direct_ok = true;
  f.depth_rect = {0, 0, 1280, 720};
  f.motion_rect = {0, 0, 1280, 720};
  f.mv_x = 1280.f;
  f.mv_y = 720.f;
  return f;
}

static void test_drs_and_slot_motion() {
  Mock io;
  IlState1 l{};
  auto ensure = [&](unsigned w) {
    assert(il_ensure1(io, l, w, 720, 3, 2, 1920, 1080));
  };
  ensure(1280);
  const int before = io.made;
  for (int k = 0; k < 120; k++) {
    l.valid = true;
    ensure(k % 2 ? 1280 : 1312);
    assert(!l.valid && l.composed && !l.hist && l.ring[2] && !l.ring[3]);
    assert(io.made == before && io.freed == 0);
  }
  NetCall c{};
  c.width = 1280;
  c.height = 720;
  c.slot_motion = l.composed;
  c.use_slot_motion();
  assert(c.motion == l.composed && c.mv_x / c.motion_rect.width == 1 &&
         c.mv_y / c.motion_rect.height == 1);
  io.compose = false;
  ensure(1280);
  assert(!l.composed && l.hist && !l.ring[0]);
  io.compose = true;
  ensure(1280);
  assert(l.composed && !l.hist);
  il_release1(io, l);
  assert(io.made == io.freed);
}

static void test_lazy_stage_interleaved_and_pending_build() {
  Mock io;
  io.stage_ready = false;
  io.lazy_pass = true;
  io.temporal_on = true;
  io.compose = true;
  io.net_rc = -1; // simulate background network build (passthrough)

  FlowState o{};
  Settings s{};
  s.passes_mode = 1; // Passes (fast)
  s.fast_method = 0; // Interleaved
  s.fast_interleaved_passes = 3;
  FlowFrame f = make_frame();

  // Frames 1..3: ensure_stage() runs on Frame 1 so requested == 3 immediately;
  // each frame creates one pass (kMade) without burning a plain pass on slot 0.
  for (int frame = 0; frame < 3; ++frame) {
    assert(!flow_run(io, o, f, s, 1u));
    assert(io.calls.empty());
  }
  assert(io.ensure_calls == 1);
  assert(io.stage_ready);
  assert(io.created.size() == 3 && io.created[0] && io.created[1] && io.created[2]);
  assert(io.logs.size() == 1 && io.logs[0] == "Passes (fast) Interleaved");
  io.logs.clear();

  // Frame 4: network is still building (returns -1). Interleaved stays uninitialized,
  // emits no error logs, and finish() closes the opened outer run cleanly.
  assert(!flow_run(io, o, f, s, 1u));
  assert(io.calls.size() == 1);
  assert(io.calls[0].interleaved_slots == 3 && io.calls[0].pass == 0 && io.calls[0].reset);
  assert(!o.il1.valid && o.latch);
  assert(io.logs.empty());
  assert(io.run_begins == 1 && io.run_ends == 0 && io.outer_aborts == 1 && !io.outer_open);

  // Frame 5: pass 0 succeeds (0) but pass 1 is still pending (-1).
  // Interleaved must stay uninitialized (valid == false, latch == true) with zero error spam.
  io.calls.clear();
  io.net_rc = 0;
  io.fail_on_call = 1;
  io.fail_on_rc = -1;
  assert(!flow_run(io, o, f, s, 1u));
  assert(io.calls.size() == 2);
  assert(!o.il1.valid && o.latch);
  assert(io.logs.empty());
  assert(io.outer_aborts == 2 && !io.outer_open);

  // Frame 6: build completes (all passes return 0). Full !L.valid init runs slots 0..2
  // synchronously with reset == true, interleaved_slots == 3, and invokes Stage recorders.
  io.calls.clear();
  io.fail_on_call = -1;
  g_stage_records = 0;
  g_stage_il_records = 0;
  assert(flow_run(io, o, f, s, 1u));
  assert(o.il1.valid && !o.latch);
  assert(io.calls.size() == 3);
  assert(g_stage_records > 0 && g_stage_il_records > 0);
  assert(io.run_ends == 1 && !io.outer_open);
  for (uint32_t k = 0; k < 3; ++k) {
    assert(io.calls[k].pass == k);
    assert(io.calls[k].interleaved_slots == 3);
    assert(io.calls[k].reset);
    assert(!io.calls[k].slot_motion);
    assert(!io.calls[k].history);
  }

  // Feed the exact slot calls into TemporalCadence (N = 4, coprime with 3) and
  // verify steady-state stagger + coalesced io.use() on dual-bound ring/pyr surfaces.
  nr::TemporalCadence cad[3];
  for (uint32_t k = 0; k < 3; ++k) {
    assert(cad[k].next(4));
    cad[k].stagger_interleaved_start(k, 3, 4);
  }
  io.ring0_ptr = o.il1.ring[0].h;
  io.saw_conflicting_use = false;
  io.saw_duplicate_il_use = false;
  io.saw_dual_bound_write = false;
  for (uint32_t step = 1; step <= 12; ++step) {
    io.calls.clear();
    assert(flow_run(io, o, f, s, 1u));
    assert(io.calls.size() == 1);
    const NetCall &nc = io.calls[0];
    const uint32_t expected_slot = step % 3;
    assert(nc.pass == expected_slot);
    assert(nc.interleaved_slots == 3);
    assert(!nc.reset);
    assert(nc.slot_motion == o.il1.composed);
    assert(!nc.history);
    const bool expected_full = (step % 4 == 0);
    assert(cad[expected_slot].next(4) == expected_full);
    cad[expected_slot].stagger_interleaved_start(expected_slot, 3, 4);
  }
  assert(!io.saw_conflicting_use);
  assert(!io.saw_duplicate_il_use);
  assert(io.saw_dual_bound_write);

  // Mid-run rebuild (returns -1) must invalidate Interleaved without error spam.
  io.net_rc = -1;
  io.logs.clear();
  assert(!flow_run(io, o, f, s, 1u));
  assert(!o.il1.valid && o.latch);
  assert(io.logs.empty());
  assert(!io.outer_open);

  flow_release(io, o);
  assert(io.made == io.freed);
}

static void test_missing_il_motion_falls_back_under_temporal() {
  Mock io;
  io.stage_ready = true;
  io.temporal_on = true;
  io.compose = false; // simulate missing wilsjo2_il_mv.spv while Temporal is active
  io.net_rc = 0;

  FlowState o{};
  Settings s{};
  s.passes_mode = 1;
  s.fast_method = 0;
  s.fast_interleaved_passes = 3;
  FlowFrame f = make_frame();

  assert(flow_run(io, o, f, s, 1u));
  assert(io.calls.size() == 1);
  assert(io.calls[0].interleaved_slots == 0);
  assert(!o.il1.valid);

  // When Temporal is off, Interleaved may run without il_mv using L.hist.
  io.calls.clear();
  io.temporal_on = false;
  assert(flow_run(io, o, f, s, 1u));
  assert(io.calls.size() == 3);
  assert(io.calls[0].interleaved_slots == 3);
  assert(o.il1.valid && o.il1.hist && !o.il1.composed);

  flow_release(io, o);
  assert(io.made == io.freed);
}

static void test_pending_does_not_disable_spatial() {
  Mock io;
  io.stage_ready = true;
  io.lazy_pass = false;
  io.net_rc = -1;

  FlowState o{};
  Settings s{};
  s.passes_mode = 0;
  s.passes = 1;
  s.spatial = true;
  FlowFrame f = make_frame();

  // Pending build (-1) must NOT trip spatial_failed or spam failure logs.
  assert(!flow_run(io, o, f, s, 1u));
  assert(!o.spatial_failed);
  assert(o.latch);
  assert(io.logs.empty());
  assert(!io.outer_open);

  // Hard failure (+1) DOES disable spatial_failed and logs once.
  io.net_rc = 1;
  assert(!flow_run(io, o, f, s, 1u));
  assert(o.spatial_failed);
  assert(!io.logs.empty());
  assert(!io.outer_open);

  flow_release(io, o);
  assert(io.made == io.freed);
}

int main() {
  test_drs_and_slot_motion();
  test_lazy_stage_interleaved_and_pending_build();
  test_missing_il_motion_falls_back_under_temporal();
  test_pending_does_not_disable_spatial();
  puts("wilsjo2 DRS, lazy Interleaved stagger, pending build, fallback, and barrier coalescing: PASS");
}

namespace nr::wilsjo2 {
struct Stage::Impl {};
Stage::Stage(const HostDevice &, const std::string &) {}
Stage::~Stage() = default;
PassControls pass_controls(const Settings &s, uint32_t) {
  PassControls p;
  p.preset = std::min(s.preset, 3u);
  p.style = std::min(s.style, 2u);
  p.intensity = s.intensity;
  p.local_structure = s.local_structure;
  p.local_tone = s.local_tone;
  p.skin_structure = s.skin_structure;
  p.auto_mask = s.auto_mask;
  return p;
}
float working_scale(const Settings &s) { return s.working_scale; }
void work_extent(const Settings &, float scale, uint32_t w, uint32_t h,
                 uint32_t *ww, uint32_t *wh) {
  *ww = uint32_t(float(w) * scale + 0.5f);
  *wh = uint32_t(float(h) * scale + 0.5f);
}
uint32_t passes_requested(const Settings &s) {
  if (s.passes_mode == 1)
    return s.fast_method == 0 ? std::clamp(s.fast_interleaved_passes, 2u, 8u) : 1u;
  return std::clamp(s.passes, 1u, s.unlock_passes ? kMaxPasses : 3u);
}
void exposure_constants(const Settings &, bool, float, uint32_t, uint32_t, Constants &c) {
  c = {};
}
Constants encode_constants(const Settings &, Constants, bool, uint32_t, uint32_t) { return {}; }
Constants meter_constants(Constants) { return {}; }
Constants auto_exposure_constants(Constants) { return {}; }
Constants resolve_constants(const Settings &, Constants, bool, uint32_t, uint32_t, float) { return {}; }
bool Stage::has(Mode) const { return true; }
void Stage::record(VkCommandBuffer, const Dispatch &) { ++g_stage_records; }
void Stage::record_il(VkCommandBuffer, uint32_t, uint32_t, const FastImage *,
                      uint32_t, const void *, uint32_t, uint32_t, uint32_t) {
  ++g_stage_il_records;
}
void Stage::record_fast(VkCommandBuffer, uint32_t, const FastImage *, uint32_t,
                        const void *, uint32_t, uint32_t, uint32_t) {}
bool Stage::has_il_ga() const { return false; }
} // namespace nr::wilsjo2
