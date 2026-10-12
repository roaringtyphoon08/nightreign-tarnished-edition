// Original hashing/data-scope tests. No game, native engine or GPU call.
#include "thumbnail_proof.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace chr::render::thumbnail;
unsigned checks=0;
void Check(bool value){++checks;if(!value){std::fprintf(stderr,"FAIL thumbnail proof %u\n",checks);std::exit(1);}}
bool Same(const CpuProofV1& a,const CpuProofV1& b){return a.draft==b.draft&&a.coefficients==b.coefficients&&a.facePositions==b.facePositions&&a.bundle==b.bundle&&a.faceBytes==b.faceBytes&&a.bundleBytes==b.bundleBytes&&a.available==b.available;}
int main(){
    std::array<std::uint8_t,288> draft{};std::array<float,130> coefficients{};
    std::vector<std::uint8_t> bundle(64);CpuProofV1 zero{};
    Check(BuildCpuProofV1(draft,coefficients.data(),130,bundle.data(),bundle.size(),32,zero));
    // Independently calculated SHA256 fixtures: zero-filled32,64,288,520 bytes.
    char hex[65]{};ProofHex(zero.draft,hex);Check(!std::strcmp(hex,"2d5565fb483d8ea4525a7a9229677d1038ad34b6e22c8d5152e1d7f7b9817597"));
    ProofHex(zero.coefficients,hex);Check(!std::strcmp(hex,"20aa497d9bd4c19e851e3df6e386700faada213db38acf7679f6365832830b3d"));
    ProofHex(zero.facePositions,hex);Check(!std::strcmp(hex,"66687aadf862bd776c8fc18b8e9f8e20089714856ee233b3902a591d0d5f2925"));
    ProofHex(zero.bundle,hex);Check(!std::strcmp(hex,"f5a5fd42d16a20302798ef6ed309979b43003d2320d9f0e8ea9831a92759fb4b"));
    CpuProofV1 same{};Check(BuildCpuProofV1(draft,coefficients.data(),130,bundle.data(),64,32,same)&&Same(zero,same));
    std::vector<std::uint8_t> maximum(ProofMaximumBundleBytes);CpuProofV1 maximumProof{};
    Check(BuildCpuProofV1(draft,coefficients.data(),130,maximum.data(),maximum.size(),ProofMaximumFaceBytes,maximumProof));
    Check(maximumProof.available&&maximumProof.bundleBytes==maximum.size()&&maximumProof.faceBytes==ProofMaximumFaceBytes);
    for(unsigned i=0;i<15;++i){
        auto changedDraft=draft;changedDraft[48]=static_cast<std::uint8_t>(i+1);
        auto changedCoefficients=coefficients;changedCoefficients[4]=static_cast<float>(i+1);
        auto changedBundle=bundle;changedBundle[4]=static_cast<std::uint8_t>(i+1);
        CpuProofV1 value{};Check(BuildCpuProofV1(changedDraft,changedCoefficients.data(),130,changedBundle.data(),64,32,value));
        Check(value.draft!=zero.draft&&value.coefficients!=zero.coefficients&&value.facePositions!=zero.facePositions&&value.bundle!=zero.bundle);
        for(unsigned j=0;j<i;++j){auto priorDraft=draft;priorDraft[48]=static_cast<std::uint8_t>(j+1);auto priorCoefficients=coefficients;priorCoefficients[4]=static_cast<float>(j+1);auto priorBundle=bundle;priorBundle[4]=static_cast<std::uint8_t>(j+1);CpuProofV1 prior{};
            Check(BuildCpuProofV1(priorDraft,priorCoefficients.data(),130,priorBundle.data(),64,32,prior));
            Check(value.draft!=prior.draft&&value.coefficients!=prior.coefficients&&value.facePositions!=prior.facePositions&&value.bundle!=prior.bundle);
        }
    }
    auto changedTail=bundle;changedTail[48]=1;CpuProofV1 tail{};Check(BuildCpuProofV1(draft,coefficients.data(),130,changedTail.data(),64,32,tail));
    Check(tail.draft==zero.draft&&tail.coefficients==zero.coefficients&&tail.facePositions==zero.facePositions&&tail.bundle!=zero.bundle);
    const auto beforeDraft=draft;const auto beforeCoefficients=coefficients;const auto beforeBundle=bundle;
    const float* counts[]{nullptr,coefficients.data()};
    for(const auto* pointer:counts)for(std::size_t count:{std::size_t{0},std::size_t{129},std::size_t{130},std::size_t{131}}){
        CpuProofV1 out=zero;const bool ok=BuildCpuProofV1(draft,pointer,count,bundle.data(),64,32,out);
        Check(ok==(pointer&&count==130));if(!ok)Check(Same(out,zero));
    }
    for(std::size_t bytes:{std::size_t{0},std::size_t{31},std::size_t{33},ProofMaximumFaceBytes+16,ProofMaximumBundleBytes+16}){
        CpuProofV1 out=zero;Check(!BuildCpuProofV1(draft,coefficients.data(),130,bundle.data(),64,bytes,out)&&Same(out,zero));
    }
    for(std::size_t bytes:{std::size_t{0},std::size_t{16},std::size_t{33},ProofMaximumBundleBytes+16}){
        CpuProofV1 out=zero;Check(!BuildCpuProofV1(draft,coefficients.data(),130,bundle.data(),bytes,32,out)&&Same(out,zero));
    }
    CpuProofV1 out=zero;Check(!BuildCpuProofV1(draft,coefficients.data(),130,nullptr,64,32,out)&&Same(out,zero));
    Check(draft==beforeDraft&&coefficients==beforeCoefficients&&bundle==beforeBundle);
    std::printf("PASS %u thumbnail owned-output proof checks\n",checks);
}
