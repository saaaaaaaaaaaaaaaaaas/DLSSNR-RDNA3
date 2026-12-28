// Standalone CPU test. Link this file alone, without the Vulkan Stage
// implementation.
#include "nr_wilsjo2_flow.hpp"
#include <cassert>
using namespace nr::wilsjo2;
struct Mock : FlowIo {
  int made = 0, freed = 0;
  bool compose = true;
  Surf make(Fmt, uint32_t, uint32_t, bool) override {
    return {reinterpret_cast<void *>(uintptr_t(++made))};
  }
  void retire(Surf &x) override {
    if (x)
      ++freed;
    x = {};
  }
  bool sized() const override { return true; }
  bool compose_slot_motion() const override { return compose; }
  void use(Surf, Access) override {}
  bool record(const Recorder &) override { return false; }
  bool has(Mode) const override { return false; }
  bool has_fast() const override { return false; }
  bool stage_failed() const override { return false; }
  PassReady pass(uint32_t, const PassControls &, uint32_t, uint32_t) override {
    return PassReady::kFailed;
  }
  void release_passes(size_t) override {}
  int network(const NetCall &) override { return 1; }
  void say(const char *) override {}
};
int main() {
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
  puts(
      "120 DRS changes, zero reallocations; mode switching and ASI scale PASS");
}
void Stage::record_il(VkCommandBuffer, uint32_t, uint32_t, const FastImage *,
                      uint32_t, const void *, uint32_t, uint32_t, uint32_t) {
  std::abort();
}
