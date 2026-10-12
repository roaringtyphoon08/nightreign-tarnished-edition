// Original offline bridge contracts. Only private generated fixtures are read.
#include "face_template_evaluation.h"
#include "face_template_manifest.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace chr::render;
namespace {
unsigned checks=0,verifiedPackets=0,cosmeticBytes=0,pinnedBytes=0,beardPackets=0,cosmeticSelectorPackets=0;
void Check(bool v) { ++checks;if(!v)throw std::runtime_error("Template bridge check"+std::to_string(checks)); }
std::vector<uint8_t> Read(const std::filesystem::path& p,size_t size) {
    std::ifstream f(p,std::ios::binary|std::ios::ate);Check(bool(f));Check(f.tellg()==static_cast<std::streamoff>(size));
    f.seekg(0);std::vector<uint8_t>b(size);f.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(size));Check(bool(f));return b;
}
std::string Name(const char* prefix,uint32_t n) {char b[32]{};std::snprintf(b,sizeof(b),"%s%04u",prefix,n);return b;}
void Set(FaceDraft& d,size_t offset,uint32_t v) {std::memcpy(d.data()+offset,&v,4);}
bool Same(FaceWorkTicket a,FaceWorkTicket b) {
    return a.owner.editorEpoch==b.owner.editorEpoch && a.owner.previewRevision==b.owner.previewRevision &&
        a.owner.generationOrdinal==b.owner.generationOrdinal && a.bindingSerial==b.bindingSerial &&
        a.draftSerial==b.draftSerial && a.attemptSerial==b.attemptSerial && a.slot==b.slot;
}
FaceWorkItem Work(const std::vector<uint8_t>& raw) {
    FaceWorkItem w{};std::copy(raw.begin(),raw.end(),w.draft.begin());
    w.ticket={{11,12,13},21,22,23,0};return w;
}
FaceEvaluationEligibility Gate(const FaceWorkItem& w,std::string_view body,std::string_view face) {
    FaceEvaluationEligibility g{};g.owner=w.ticket.owner;g.slot=w.ticket.slot;g.bodyResource=body;g.faceResource=face;
    g.resourceReference=w.draft;g.verifiedAppearanceVariants=true;return g;
}
void Packet(const FaceCompletedWork& out,const FaceWorkItem& w,const std::vector<uint8_t>& coeff,const std::vector<uint8_t>& positions) {
    Check(Same(out.ticket,w.ticket));Check(out.bytes && out.bytes->size()==528+positions.size());
    Check(std::equal(coeff.begin(),coeff.end(),out.bytes->begin()));
    Check(std::all_of(out.bytes->begin()+520,out.bytes->begin()+528,[](uint8_t v){return !v;}));
    Check(std::equal(positions.begin(),positions.end(),out.bytes->begin()+528));++verifiedPackets;
}
}
int main(int argc,char**argv) {
    try {
        Check(argc==3);const std::filesystem::path fixtures=argv[1];auto shared=Read(argv[2],1945936);
        for(const auto& r:chr_face_templates::kTemplates) {
            auto geom=Read(fixtures/(Name("fg_a_",r.selector+100)+".bin"),r.payloadBytes);
            auto context=FaceTemplateCpuContext::Create(r.selector,geom.data(),geom.size(),shared.data(),shared.size());Check(bool(context));Check(context->selector()==r.selector);
            // Context owns both input datasets; changed caller storage cannot alter output.
            geom[0]^=1;shared[0]^=1;
            for(const auto* state:{"reference","brow0","brow255"}) {
                auto raw=Read(fixtures/(std::string(state)+"-face.bin"),288);
                auto coeff=Read(fixtures/(std::string(state)+"-coefficients.bin"),520);
                auto positions=Read(fixtures/(Name("fg_a_",r.selector+100)+"-"+state+"-positions.bin"),r.positionBytes);
                for(uint32_t muscle=0;muscle<2;++muscle)for(uint32_t body=0;body<2;++body)for(uint32_t beard=0;beard<2;++beard) {
                    auto w=Work(raw);Set(w.draft,12,r.selector+100*muscle);w.ticket.slot=(r.selector+muscle+body)%4;
                    const auto bodyName=Name(body?"fc_f_":"fc_m_",r.selector%10+100*muscle),faceName=Name("FG_A_",r.selector+100);
                    auto gate=Gate(w,bodyName,faceName);Set(w.draft,0x1c,beard);FaceCompletedWork out{};
                    Check(EvaluateFaceTemplateWork(context,w,gate,body,r.positionBytes,out)==FaceEvaluationStatus::Success);Packet(out,w,coeff,positions);
                }
            }
            geom[0]^=1;shared[0]^=1;
        }
        Check(verifiedPackets==432);
        const auto& r=chr_face_templates::kTemplates.front();auto geom=Read(fixtures/"fg_a_0100.bin",r.payloadBytes);
        auto context=FaceTemplateCpuContext::Create(0,geom.data(),geom.size(),shared.data(),shared.size());Check(bool(context));
        auto work=Work(Read(fixtures/"reference-face.bin",288));auto gate=Gate(work,"fc_m_0000","FG_A_0100");
        FaceCompletedWork baseline{};Check(EvaluateFaceTemplateWork(context,work,gate,0,r.positionBytes,baseline)==FaceEvaluationStatus::Success);
        FaceCompletedWork sentinel{{{91,92,93},94,95,96,3},std::make_shared<const FaceResultBytes>(size_t(7),uint8_t(0x5a))};
        auto refused=[&](const FaceWorkItem& w,const FaceEvaluationEligibility& g,uint32_t body,size_t size,FaceEvaluationStatus status) {
            auto out=sentinel;Check(EvaluateFaceTemplateWork(context,w,g,body,size,out)==status);
            Check(Same(out.ticket,sentinel.ticket) && out.bytes==sentinel.bytes && *out.bytes==FaceResultBytes(7,0x5a));
        };
        for(unsigned i=0;i<9;++i) {
            auto w=work;
            if(i==0)w.ticket.bindingSerial=0;if(i==1)w.ticket.draftSerial=0;if(i==2)w.ticket.attemptSerial=0;
            if(i==3)w.ticket.owner.editorEpoch=0;if(i==4)w.ticket.owner.previewRevision=0;if(i==5)w.ticket.owner.generationOrdinal=0;
            if(i==6)w.ticket.slot=4;if(i==7)++w.ticket.owner.previewRevision;if(i==8)w.ticket.slot=1;
            refused(w,gate,0,r.positionBytes,FaceEvaluationStatus::InvalidWork);
        }
        for(auto body:{"fc_f_0000","FC_M_0000","fc_m_0100","fc_m_0001","fc_m_00000"}) {auto g=gate;g.bodyResource=body;refused(work,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);}
        for(auto face:{"FG_A_0110","fg_a_0100","FG_B_0100","FG_A_01000"}) {auto g=gate;g.faceResource=face;refused(work,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);}
        refused(work,gate,1,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);refused(work,gate,2,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
        for(uint32_t selector:{3u,6u,9u,53u,60u,153u,160u,200u,255u,256u,0xffffffffu}) {
            auto w=work;Set(w.draft,12,selector);refused(w,gate,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
        }
        {auto w=work;Set(w.draft,12,10);auto g=gate;g.faceResource="FG_A_0110";refused(w,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);}
        {auto g=gate;g.verifiedAppearanceVariants=false;refused(work,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);}
        {auto g=gate;g.resourceReference[0]^=1;refused(work,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);}
        for(size_t bytes:{size_t(0),size_t(25135),size_t(25393),size_t(26528)})refused(work,gate,0,bytes,FaceEvaluationStatus::UnsupportedResources);
        refused(work,gate,0,26512,FaceEvaluationStatus::CpuRefused); // plausible but wrong for this context
        {auto out=sentinel;Check(EvaluateFaceTemplateWork({},work,gate,0,r.positionBytes,out)==FaceEvaluationStatus::InvalidWork);Check(out.bytes==sentinel.bytes && Same(out.ticket,sentinel.ticket));}

        // Independent numeric/RGB offsets, not derived from the admission helper.
        bool cosmetic[288]{};
        for(size_t start:{0xb3u,0xbau,0xbeu,0xc2u,0xc6u,0xcau,0xceu,0xd5u,0xdbu,0xdeu,0xe3u,0xe6u,0xeau,0xefu,0xf2u,0xf6u,0xfcu,0x102u,0x108u,0x10bu})
            for(size_t i=start;i<start+3;++i)cosmetic[i]=true;
        for(size_t i:{0xacu,0xadu,0xaeu,0xafu,0xb0u,0xb1u,0xb2u,0xb6u,0xb7u,0xb8u,0xb9u,0xbdu,0xc1u,0xc5u,0xc9u,0xcdu,0xd1u,0xd2u,0xd3u,0xd4u,0xd8u,0xd9u,0xdau,0xe1u,0xe2u,0xe9u,0xedu,0xeeu,0xf5u,0xf9u,0xfau,0xfbu,0xffu,0x100u,0x101u,0x105u,0x106u,0x107u})cosmetic[i]=true;
        for(size_t i=0;i<288;++i) {
            auto w=work;w.draft[i]^=1;
            if(cosmetic[i]) {FaceCompletedWork out{};Check(EvaluateFaceTemplateWork(context,w,gate,0,r.positionBytes,out)==FaceEvaluationStatus::Success);Check(*out.bytes==*baseline.bytes);++cosmeticBytes;}
            else if(i==0x1c) {FaceCompletedWork out{};Check(EvaluateFaceTemplateWork(context,w,gate,0,r.positionBytes,out)==FaceEvaluationStatus::Success);Check(*out.bytes==*baseline.bytes);}
            else if(i<0x2c || i>=0xac) {refused(w,gate,0,r.positionBytes,i<12?FaceEvaluationStatus::InvalidWork:FaceEvaluationStatus::UnsupportedResources);++pinnedBytes;}
        }
        Check(cosmeticBytes==98 && pinnedBytes==61);
        // Whole-dword beard admission requires the appearance-resource gate.
        // Geometry parity is independent of each valid reference/input pairing.
        for(uint32_t body=0;body<2;++body)for(uint32_t reference=0;reference<2;++reference)for(uint32_t beard=0;beard<2;++beard) {
            auto w=work;Set(w.draft,0x1c,beard);auto g=gate;
            g.bodyResource=body?"fc_f_0000":"fc_m_0000";Set(g.resourceReference,0x1c,reference);
            FaceCompletedWork out{};Check(EvaluateFaceTemplateWork(context,w,g,body,r.positionBytes,out)==FaceEvaluationStatus::Success);
            Check(*out.bytes==*baseline.bytes && Same(out.ticket,w.ticket));++beardPackets;
            Check(CompatibleGeneralFaceDraft(w.draft.data(),g.resourceReference.data(),false,false,false)==(beard==reference));
            g.verifiedAppearanceVariants=false;refused(w,g,body,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
        }
        Check(beardPackets==8);
        for(uint32_t body=0;body<2;++body)for(uint32_t invalid:{2u,255u,256u,257u,65536u,16777216u,0xffffffffu}) {
            auto w=work;auto g=gate;g.bodyResource=body?"fc_f_0000":"fc_m_0000";
            Set(w.draft,0x1c,invalid);refused(w,g,body,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
            w=work;Set(g.resourceReference,0x1c,invalid);refused(w,g,body,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
        }
        {auto w=work;Set(w.draft,16,100);Set(w.draft,24,16);Set(w.draft,40,3);auto g=gate;g.verifiedHairStyles=true;g.verifiedStyleVariants=true;
            FaceCompletedWork out{};Check(EvaluateFaceTemplateWork(context,w,g,0,r.positionBytes,out)==FaceEvaluationStatus::Success);Check(*out.bytes==*baseline.bytes);
            Set(w.draft,24,17);refused(w,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);}
        // Accessory/decal selectors change native resources, not face coefficients.
        // Their caller must provide the separate resource-ownership qualification.
        for(uint32_t body=0;body<2;++body)for(uint32_t accessory:{0u,2u,1u,10u})for(uint32_t decal=0;decal<=38;++decal) {
            if(decal==19)continue;
            auto w=work;Set(w.draft,0x20,accessory);Set(w.draft,0x24,decal);
            auto g=gate;g.bodyResource=body?"fc_f_0000":"fc_m_0000";g.verifiedCosmeticVariants=true;
            FaceCompletedWork out{};Check(EvaluateFaceTemplateWork(context,w,g,body,r.positionBytes,out)==FaceEvaluationStatus::Success);
            Check(*out.bytes==*baseline.bytes && Same(out.ticket,w.ticket));++cosmeticSelectorPackets;
            g.verifiedCosmeticVariants=false;
            if(accessory || decal)refused(w,g,body,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
        }
        Check(cosmeticSelectorPackets==304);
        for(size_t offset:{size_t(0x20),size_t(0x24)})for(uint32_t invalid:{19u,39u,255u,256u,65536u,0xffffffffu}) {
            auto w=work;auto g=gate;g.verifiedCosmeticVariants=true;
            Set(w.draft,offset,invalid);refused(w,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
            w=work;Set(g.resourceReference,offset,invalid);refused(w,g,0,r.positionBytes,FaceEvaluationStatus::UnsupportedResources);
        }
        // Pure evaluation cannot know queue freshness; the queue must reject stale completion.
        FaceWorkQueue queue;Check(queue.Bind(0,work.ticket.owner));FaceWorkTicket submitted{};
        Check(queue.Enqueue(0,work.ticket.owner,work.draft,submitted));FaceWorkItem old{};Check(queue.Acquire(old));
        auto next=work.draft;next[0xda]^=1;Check(queue.Enqueue(0,work.ticket.owner,next,submitted));
        FaceCompletedWork result{};Check(EvaluateFaceTemplateWork(context,old,gate,0,r.positionBytes,result)==FaceEvaluationStatus::Success);
        Check(queue.Publish(result.ticket,result.bytes)==FacePublishResult::Stale);
        FaceWorkItem fresh{};Check(queue.Acquire(fresh));Check(fresh.draft==next);
        Check(EvaluateFaceTemplateWork(context,fresh,gate,0,r.positionBytes,result)==FaceEvaluationStatus::Success);
        Check(queue.Retire(0,work.ticket.owner));Check(queue.Publish(result.ticket,result.bytes)==FacePublishResult::Stale);
        Check(*baseline.bytes==*result.bytes);
        std::cout<<"{\"checks\":"<<checks<<",\"realPackets\":"<<verifiedPackets<<",\"cosmeticBytes\":"<<cosmeticBytes<<",\"pinnedBytes\":"<<pinnedBytes<<",\"beardCrossReferencePackets\":"<<beardPackets<<",\"cosmeticSelectorPackets\":"<<cosmeticSelectorPackets<<",\"passed\":true}\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
