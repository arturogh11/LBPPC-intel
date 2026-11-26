// SPDX-License-Identifier: GPL-2.0-or-later
// lbp3 (merge step G1): LittleBigPlanet 3 PC's renderer core calls into two diagnostics of their shim,
// the draw-difference recorder (lbp3_drawdiff.h, F75) and the constant scan (lbp3_f83_scan.h, F83).
// Their implementations come with the 60 fps diagnostics (PLAN section 2, steps S1-S3); until then
// both are off: no draw or dispatch is noted or skipped, no scan starts. Headers are theirs.

#include "lbp3_drawdiff.h"
#include "lbp3_f83_scan.h"

namespace Lbp3DrawDiff {

bool Enabled() {
    return false;
}
void RequestCapture() {}
bool CaptureActive() {
    return false;
}
int LastPresentCaptureIndex() {
    return -1;
}
std::string CaptureDir() {
    return {};
}
std::string CaptureStatus() {
    return {};
}
void NoteExtra(const std::string&) {}
void NoteVerts(uint64_t, uint64_t, uint32_t) {}
bool NoteDraw(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t,
              uint64_t, bool, uint64_t) {
    return false;
}
bool NoteDispatch(uint64_t, uint32_t, uint32_t, uint32_t, uint64_t, bool, uint64_t) {
    return false;
}
void NotePresent(int) {}

} // namespace Lbp3DrawDiff

namespace Lbp3F83 {
void StartScan(const float*, u32, uintptr_t) {}
} // namespace Lbp3F83
