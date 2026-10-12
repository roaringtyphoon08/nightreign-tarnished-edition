// Original offline integration tests. Fixtures stay private under local/.
#include "face_evaluation.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace chr::render;
namespace {
unsigned checks=0;
void Check(bool value) { ++checks;if(!value) throw std::runtime_error("Face evaluation check failed at"+std::to_string(checks)); }
std::vector<std::uint8_t> Read(const char* path,std::size_t exact) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);Check(bool(input));
    Check(input.tellg()==static_cast<std::streamoff>(exact));input.seekg(0);
    std::vector<std::uint8_t> bytes(exact);input.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    Check(bool(input));return bytes;
}
FaceWorkItem Acquire(FaceWorkQueue& queue,FaceOwnerKey owner,const FaceDraft& draft,unsigned slot=0) {
    FaceWorkTicket ticket{};Check(queue.Enqueue(slot,owner,draft,ticket));FaceWorkItem work{};
    Check(queue.Acquire(work));Check(bool(work.ticket)&&work.ticket.attemptSerial!=0);return work;
}
bool SameTicket(FaceWorkTicket a,FaceWorkTicket b) {
    return a.owner.editorEpoch==b.owner.editorEpoch && a.owner.previewRevision==b.owner.previewRevision &&
        a.owner.generationOrdinal==b.owner.generationOrdinal && a.slot==b.slot && a.bindingSerial==b.bindingSerial &&
        a.draftSerial==b.draftSerial && a.attemptSerial==b.attemptSerial;
}
}
int main(int argc,char** argv) {
    try {
        Check(argc==4);auto data=Read(argv[1],1945936),face=Read(argv[2],288),expected=Read(argv[3],FacePacketV1::Bytes);
        auto context=FaceCpuContext::Create(data.data(),data.size());Check(bool(context));
        data[0]^=1;Check(!FaceCpuContext::Create(data.data(),data.size()));data[0]^=1;
        Check(!FaceCpuContext::Create(nullptr,data.size()));Check(!FaceCpuContext::Create(data.data(),data.size()-1));
        FaceDraft draft{};std::copy(face.begin(),face.end(),draft.begin());
        const FaceOwnerKey owner{1,2,3};FaceWorkQueue queue;Check(queue.Bind(0,owner));
        auto work=Acquire(queue,owner,draft);
        FaceEvaluationEligibility eligibility{owner,0,"fc_m_0000","FG_A_0100",draft};
        FaceCompletedWork output{};
        Check(EvaluateFaceWork(context,work,eligibility,output)==FaceEvaluationStatus::Success);
        Check(bool(output)&&*output.bytes==expected&&SameTicket(work.ticket,output.ticket));
        const auto original=output.bytes;
        Check(queue.Publish(output.ticket,output.bytes)==FacePublishResult::Accepted);
        Check(queue.ReadResult(0,owner).bytes==original);
        // Every refusal preserves a previously populated output object.
        auto refuse=[&](FaceWorkItem input,FaceEvaluationEligibility gate,FaceEvaluationStatus wanted,bool noContext=false) {
            const auto before=output;
            Check(EvaluateFaceWork(noContext?std::shared_ptr<const FaceCpuContext>{}:context,input,gate,output)==wanted);
            Check(output.bytes==before.bytes && SameTicket(output.ticket,before.ticket));
        };
        refuse(work,eligibility,FaceEvaluationStatus::InvalidWork,true);
        for(unsigned which=0;which<7;++which) {
            auto bad=work;
            switch(which) {
            case 0:bad.ticket.bindingSerial=0;break;case 1:bad.ticket.draftSerial=0;break;
            case 2:bad.ticket.attemptSerial=0;break;case 3:bad.ticket.slot=4;break;
            case 4:bad.ticket.owner.editorEpoch=0;break;case 5:bad.ticket.owner.previewRevision++;break;
            default:bad.draft[0]^=1;break;
            }
            refuse(bad,eligibility,FaceEvaluationStatus::InvalidWork);
        }
        for(unsigned which=0;which<5;++which) {
            auto gate=eligibility;
            switch(which) {
            case 0:gate.bodyResource="fc_f_0000";break;case 1:gate.faceResource="FG_A_9999";break;
            case 2:gate.resourceReference[4]^=1;break;case 3:gate.resourceReference[0x2b]^=1;break;
            default:gate.resourceReference[0x0c]^=1;break;
            }
            refuse(work,gate,FaceEvaluationStatus::UnsupportedResources);
        }
        // Broader coefficient control bytes are permitted, resource bytes are not.
        unsigned changedPackets=0,changedPositions=0;
        for(std::size_t index:{std::size_t(0x2c),std::size_t(0x2d),std::size_t(0x40),std::size_t(0x6c),std::size_t(0x90),std::size_t(0xab)}) {
            auto changed=work;changed.draft[index]^=0x7f;
            FaceCompletedWork evaluated{};Check(EvaluateFaceWork(context,changed,eligibility,evaluated)==FaceEvaluationStatus::Success);
            Check(evaluated.bytes->size()==FacePacketV1::Bytes);
            if(*evaluated.bytes!=expected) ++changedPackets;
            if(std::memcmp(evaluated.bytes->data()+FacePacketV1::SelectedPositions,expected.data()+FacePacketV1::SelectedPositions,FacePacketV1::SelectedBytes)!=0)
                ++changedPositions;
            Check(*original==expected); // No mutable alias from another evaluation.
        }
        Check(changedPackets>=2);Check(changedPositions>=1); // Do not accidentally evaluate only the reference draft.
        // Independent literal byte map from the pinned native material table.
        // Do not use the production classification to choose positive tests.
        std::array<bool,288> expectedMutable{};
        std::array<bool,288> expectedRgb{};
        std::array<bool,288> expectedNumeric{};
        for(std::size_t i=44;i<172;++i) expectedMutable[i]=true;
        for(unsigned first:{179u,186u,190u,194u,198u,202u,206u,213u,219u,222u,
                            227u,230u,234u,239u,242u,246u,252u,258u,264u,267u})
            for(unsigned component=0;component<3;++component) expectedRgb[first+component]=expectedMutable[first+component]=true;
        for(unsigned i=172;i<179;++i) expectedNumeric[i]=expectedMutable[i]=true;
        for(unsigned i:{182u,183u,184u,185u,189u,193u,197u,201u,205u,209u,210u,211u,212u,
                        216u,217u,218u,225u,226u,233u,237u,238u,245u,249u,250u,
                        251u,255u,256u,257u,261u,262u,263u}) expectedNumeric[i]=expectedMutable[i]=true;
        unsigned acceptedColors=0,acceptedNumeric=0,rejectedBytes=0;
        for(std::size_t i=0;i<expectedMutable.size();++i) {
            Check(IsGeneralFaceMutableByte(i)==expectedMutable[i]);
            auto changed=work;changed.draft[i]^=0x7f;
            if(expectedRgb[i] || expectedNumeric[i]) {
                FaceCompletedWork evaluated{};
                Check(EvaluateFaceWork(context,changed,eligibility,evaluated)==FaceEvaluationStatus::Success);
                Check(evaluated.bytes && *evaluated.bytes==expected && SameTicket(changed.ticket,evaluated.ticket));
                Check(*original==expected);
                if(expectedRgb[i]) ++acceptedColors;else ++acceptedNumeric;
            } else if(!expectedMutable[i]) {
                refuse(changed,eligibility,i<12?FaceEvaluationStatus::InvalidWork:FaceEvaluationStatus::UnsupportedResources);
                ++rejectedBytes;
            }
        }
        Check(acceptedColors==60 && acceptedNumeric==38 && rejectedBytes==62);
        // Independent installed-menu selector list: a complete dword is
        // accepted only with explicit resource admission from the caller.
        auto hairGate=eligibility;hairGate.verifiedHairStyles=true;
        unsigned hairChoices=0;
        for(unsigned selector=0;selector<256;++selector) {
            auto hairWork=work;std::memcpy(hairWork.draft.data()+16,&selector,4);
            const bool listed=selector<11 || (selector>99 && selector<126);
            Check(IsVerifiedHairSelector(selector)==listed);
            if(listed) {
                FaceCompletedWork evaluated{};
                Check(EvaluateFaceWork(context,hairWork,hairGate,evaluated)==FaceEvaluationStatus::Success);
                Check(*evaluated.bytes==expected);++hairChoices;
            } else refuse(hairWork,hairGate,FaceEvaluationStatus::UnsupportedResources);
        }
        Check(hairChoices==37);
        for(unsigned bad:{256u,65536u,0xffffffffu}) {
            auto hairWork=work;std::memcpy(hairWork.draft.data()+16,&bad,4);
            refuse(hairWork,hairGate,FaceEvaluationStatus::UnsupportedResources);
        }
        auto hairOnly=work;unsigned alternate=100;std::memcpy(hairOnly.draft.data()+16,&alternate,4);
        refuse(hairOnly,eligibility,FaceEvaluationStatus::UnsupportedResources);
        // All colors together plus a geometry edit still give exactly the
        // geometry-only result: cosmetic admission cannot suppress face edits.
        auto geometry=work;geometry.draft[0x40]^=0x7f;
        auto combined=geometry;
        for(std::size_t i=0;i<288;++i) if(expectedRgb[i] || expectedNumeric[i]) combined.draft[i]^=0x7f;
        FaceCompletedWork geometryResult{},combinedResult{};
        Check(EvaluateFaceWork(context,geometry,eligibility,geometryResult)==FaceEvaluationStatus::Success);
        Check(EvaluateFaceWork(context,combined,eligibility,combinedResult)==FaceEvaluationStatus::Success);
        Check(*geometryResult.bytes==*combinedResult.bytes && *combinedResult.bytes!=expected);
        // Color-only drafts still create distinct freshness tickets even though
        // their geometry packets match. Never mask these bytes in queue identity.
        {
            FaceWorkQueue irisQueue;Check(irisQueue.Bind(0,owner));
            auto old=Acquire(irisQueue,owner,draft);auto iris=draft;
            for(std::size_t i=0;i<288;++i) if(expectedRgb[i] || expectedNumeric[i]) iris[i]^=1;
            FaceWorkTicket newest{};Check(irisQueue.Enqueue(0,owner,iris,newest));
            Check(newest.draftSerial!=old.ticket.draftSerial);
            FaceCompletedWork evaluated{};
            Check(EvaluateFaceWork(context,old,eligibility,evaluated)==FaceEvaluationStatus::Success);
            Check(irisQueue.Publish(evaluated.ticket,evaluated.bytes)==FacePublishResult::Stale);
            FaceWorkItem latest{};Check(irisQueue.Acquire(latest));Check(latest.draft==iris);
            Check(EvaluateFaceWork(context,latest,eligibility,evaluated)==FaceEvaluationStatus::Success);
            Check(evaluated.bytes && *evaluated.bytes==expected);
            Check(irisQueue.Publish(evaluated.ticket,evaluated.bytes)==FacePublishResult::Accepted);
        }
        // Acquire old work, supersede it, compute successfully, then reject publication.
        Check(queue.Cancel(0,owner));work=Acquire(queue,owner,draft);
        auto changed=draft;changed[48]=128;FaceWorkTicket next{};Check(queue.Enqueue(0,owner,changed,next));
        Check(EvaluateFaceWork(context,work,eligibility,output)==FaceEvaluationStatus::Success);
        Check(queue.Publish(output.ticket,output.bytes)==FacePublishResult::Stale);
        FaceWorkItem newer{};Check(queue.Acquire(newer));
        Check(EvaluateFaceWork(context,newer,eligibility,output)==FaceEvaluationStatus::Success);
        Check(queue.Publish(output.ticket,output.bytes)==FacePublishResult::Accepted);
        // Cancellation/rebinding prevents old computed packets crossing owner generations.
        Check(queue.Cancel(0,owner));work=Acquire(queue,owner,draft);Check(queue.Retire(0,owner));
        Check(queue.Bind(0,owner));
        Check(EvaluateFaceWork(context,work,eligibility,output)==FaceEvaluationStatus::Success);
        Check(queue.Publish(output.ticket,output.bytes)==FacePublishResult::Stale);
        // A retained immutable context serves concurrent calls even after scheduler release.
        std::array<std::future<FaceCompletedWork>,4> futures;
        for(auto& future:futures) future=std::async(std::launch::async,[retained=context,work,eligibility]() {
            FaceCompletedWork result{};
            if(EvaluateFaceWork(retained,work,eligibility,result)!=FaceEvaluationStatus::Success) throw std::runtime_error("Concurrent evaluation failed");
            return result;
        });
        context.reset();
        for(auto& future:futures) { auto result=future.get();Check(result.bytes&&*result.bytes==expected); }
        Check(*original==expected);
        // Last references were released: all four native context slots can be created again.
        std::array<std::shared_ptr<const FaceCpuContext>,4> slots;
        for(auto& slot:slots) { slot=FaceCpuContext::Create(data.data(),data.size());Check(bool(slot)); }
        Check(!FaceCpuContext::Create(data.data(),data.size()));
        queue.Disable();Check(queue.Publish(output.ticket,output.bytes)==FacePublishResult::Stale);
        std::cout<<"{\"passed\":"<<checks<<",\"referencePacketBytes\":"<<expected.size()<<",\"engineCalls\":false}\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<"\n";return 1; }
}
