// Real startup input loading in a separate process. No game hooks, frame
// callbacks, worker startup, model edits or save operations are invoked.
#define main UnusedRendererTestEntry
#pragma warning(push)
// Renaming the existing test main removes C++'s implicit return0 rule. Its
// unused entry is compiled for linkage only, never invoked by this loader test.
#pragma warning(disable:4715)
#include "runtime.cpp"
#pragma warning(pop)
#undef main
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 2;
    Check(!LoadStyleContexts(std::wstring(argv[1])+L"/missing-package"));
    Check(LoadStyleContexts(argv[1]));
    size_t count=0,beards=0;
    for(const auto& record:chr_style_variants::kRecords){
        const auto handle=StyleContext(record.family,record.selector);
        Check(bool(handle)==bool(record.meshCount));
        if(!record.meshCount)continue;
        ++count;if(record.family==4)++beards;
        std::array<float,130> coefficients{};std::vector<uint8_t> positions(record.positionBytes);
        Check(ChrFaceGenStyleEvaluateV1(handle,coefficients.data(),coefficients.size(),0,positions.data(),positions.size())==0);
        Check(ChrFaceGenStyleDestroyV1(handle)==0);
    }
    Check(count==34&&beards==11);
    printf("PASS: %u startup loader checks;34 real contexts including11 complete beard payloads, packaged binder hashes and owned CPU output; no game calls\n",checks);
}
