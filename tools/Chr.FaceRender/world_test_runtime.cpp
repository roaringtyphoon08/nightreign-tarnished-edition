// Standalone self-process-only wrapper. A private copy of the accepted runtime
// test TU renames main to void RunAcceptedWorldBaseline; no tracked runtime edits.
#include "world_lifecycle.h"
#include "../Chr.WorldAppearance/hero_identity.h"
#ifdef CHR_FACE_RENDER_WORLD_CENSUS_HEADER
#include CHR_FACE_RENDER_WORLD_CENSUS_HEADER
#endif
#ifndef CHR_FACE_RENDER_WORLD_TEST_BASE
#error Provide a private baseline runtime test translation-unit path.
#endif
#include CHR_FACE_RENDER_WORLD_TEST_BASE
namespace {
#include "world_snapshot.inl"
#include "world_cpu.inl"
#include "world_test_contract.inl"
}
int main(){RunAcceptedWorldBaseline();const auto baselineChecks=checks;RunWorldContractTests();
    std::printf("PASS: %u WORLD contract checks after %u accepted baseline checks; no game actions\n",checks-baselineChecks,baselineChecks);return 0;
}
