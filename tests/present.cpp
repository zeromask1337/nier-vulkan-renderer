// Read the original RGBA8 backbuffer, then compare the direct BGRA8 presentation
// in the same dual-output validation frame. Neither buffer is exported.
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include "renderdoc_replay.h"
REPLAY_PROGRAM_MARKER()

static int check(IReplayController* replay, uint32_t first, uint32_t last) {
  constexpr size_t width = 2560, height = 1440, bytes = width * height * 4;
  if (!first || last <= first)
    return 2;
  auto attachment = [&](uint32_t event) {
    replay->SetFrameEvent(event, true);
    auto& targets = replay->GetVulkanPipelineState()->currentPass.framebuffer.attachments;
    return targets.empty() ? ResourceId() : targets[0].resource;
  };
  auto a = attachment(first);
  if (a == ResourceId()) return 3;
  auto reference = replay->GetTextureData(a, {0, 0, 0});
  auto b = attachment(last);
  if (a == b || b == ResourceId()) return 4;
  auto presented = replay->GetTextureData(b, {0, 0, 0});
  if (reference.size() != bytes || presented.size() != bytes) return 5;
  uint64_t different[4]{}, active = 0, asymmetric = 0, nonzeroAlpha = 0;
  unsigned worst = 0;
  for (size_t p = 0; p < bytes; p += 4) {
    active += reference[p] || reference[p+1] || reference[p+2];
    asymmetric += reference[p] != reference[p+2];
    nonzeroAlpha += reference[p+3] != 0;
    for (unsigned c = 0; c < 4; ++c) {
      auto delta = unsigned(std::abs(int(reference[p+c]) - int(presented[p+(c<3 ? 2-c : c)])));
      different[c] += delta != 0;
      if (delta > worst) worst = delta;
    }
  }
  std::cout << "reference_event,output_event,pixels,nonblack,asymmetric,nonzero_alpha,diff_r,diff_g,diff_b,diff_a,max_difference\n"
            << first << "," << last << "," << bytes/4 << "," << active << "," << asymmetric << "," << nonzeroAlpha;
  for (auto v : different) std::cout << "," << v;
  std::cout << "," << worst << "\n";
  if (!active || !asymmetric) return 6;
  return worst != 0;
}

int main(int argc, char** argv) {
  if (argc != 4) return 64;
  RENDERDOC_InitialiseReplay(GlobalEnvironment(), {});
  auto cap = RENDERDOC_OpenCaptureFile();
  auto result = cap->OpenFile(argv[1], "rdc", nullptr);
  IReplayController* r = nullptr;
  if (result.OK()) rdctie(result,r) = cap->OpenCapture(ReplayOptions(), nullptr);
  cap->Shutdown();
  int status = 65;
  if (r) {
    status = check(r, std::stoul(argv[2]), std::stoul(argv[3]));
    r->Shutdown();
  }
  RENDERDOC_ShutdownReplay();
  return status;
}
