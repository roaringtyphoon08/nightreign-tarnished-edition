void RunEyeSubmissionTests(){
    const auto start=checks;
    alignas(16) unsigned char model[0x78]{},resource[0x380]{},interfaceBytes[0x18]{},descriptor[0xd0]{},context[0x118]{},overrideFlags[0x40]{};
    EyeSubmissionOwner owner{2,0,7,3,reinterpret_cast<uintptr_t>(model),reinterpret_cast<uintptr_t>(resource),123};
    Put(model,0,base+0x2c932b8);Put(model,0x70,owner.resource);
    Put(interfaceBytes,0,base+0x2c93388);Put(interfaceBytes,8,owner.resource);Put(interfaceBytes,16,owner.sourceContext);
    Put(context,0x114,uint32_t{0xfedc1234});Put(resource,0x370,uint32_t{0x80000060});
    Put(descriptor,8,uint8_t{9});Put(descriptor,0xd,uint8_t{3});Put(descriptor,0xb0,uintptr_t{0x111});
    Put(descriptor,0x28,uintptr_t{0x222});Put(descriptor,0x30,uintptr_t{0x333});
    const Submission args{model,context,interfaceBytes,0,descriptor,0,0,0,0,0,0};
    EyeSubmissionSample sample{};Check(ReadEyeSubmission(args,owner,sample));
    Check(sample.pass==0xfedc1234&&sample.flags==0x80000060&&sample.flagsOverride==0);
    Check(sample.table==0x111&&sample.material==0x222&&sample.nativeHelper==0x333&&sample.dispatch==9&&sample.dispatchD==3);
    Put(descriptor,0xc8,reinterpret_cast<uintptr_t>(overrideFlags));Put(overrideFlags,0x38,uint32_t{0x12345678});
    Check(ReadEyeSubmission(args,owner,sample));Check(sample.flags==0x12345678&&sample.flagsOverride==reinterpret_cast<uintptr_t>(overrideFlags));
    Put(descriptor,0xc8,uintptr_t{1});Check(!ReadEyeSubmission(args,owner,sample));
    Put(descriptor,0xc8,uintptr_t{0});Put(interfaceBytes,16,uintptr_t{124});Check(!ReadEyeSubmission(args,owner,sample));
    Put(interfaceBytes,16,owner.sourceContext);Put(model,0x70,uintptr_t{0});Check(!ReadEyeSubmission(args,owner,sample));
    Put(model,0x70,owner.resource);Check(!ReadEyeSubmission(args,{},sample));
    EyeSubmissionOwner stamp{};Check(StampEyeOwner(stamp,owner,owner.model,owner.resource,owner.sourceContext));
    Check(stamp.domain==2&&stamp.generation==7&&stamp.binding==3);
    stamp={};Check(!StampEyeOwner(stamp,owner,owner.model+1,owner.resource,owner.sourceContext)&&!stamp);
    Check(!StampEyeOwner(stamp,owner,owner.model,owner.resource+1,owner.sourceContext)&&!stamp);
    Check(!StampEyeOwner(stamp,owner,owner.model,owner.resource,owner.sourceContext+1)&&!stamp);
    Check(ReadEyeSubmission(args,owner,sample));EyeSubmissionCensus census;EyeSubmissionReport report{};
    census.Record(sample,false);census.Record(sample,true);Check(census.Copy(report));
    Check(report.used==1&&report.rows[0].calls==2&&report.rows[0].injections==1);
    sample.owner.domain=1;census.Record(sample,true);Check(census.Copy(report));Check(report.used==2);
    sample.owner={};census.Record(sample,true);Check(census.Copy(report));Check(report.used==2);
    sample.owner=owner;for(unsigned i=0;i<70;++i){sample.pass=0xffff0000u+i;census.Record(sample,false);}
    census.Fault();Check(census.Copy(report));Check(report.used==64&&report.overflow==8&&report.faults==1);
    Check(report.rows[0].sample.pass==0xfedc1234);
    alignas(16) unsigned char renderContext[0x1a8]{},state[0x20]{};
    Put(renderContext,0x120,reinterpret_cast<uintptr_t>(state));Put(state,0x10,uint16_t{0xabcd});
    Put(renderContext,0x1a0,uint32_t{0x87654321});Put(renderContext,0x1a4,uint32_t{0x11223344});Put(renderContext,0x24,uint32_t{0x55667788});
    EyeBindingMetadata metadata{owner,{reinterpret_cast<void*>(uintptr_t{11}),reinterpret_cast<void*>(uintptr_t{12})}};
    Binding binding{};binding.mesh=metadata.meshes[1];EyeRasterSample raster{};
    Check(ReadEyeRaster(renderContext,metadata,binding,raster));
    Check(raster.stateWord==0xabcd&&raster.flags==0x87654321&&raster.mode==0x11223344&&raster.selector==0x55667788&&raster.meshIndex==1);
    binding.mesh=reinterpret_cast<void*>(uintptr_t{13});Check(!ReadEyeRaster(renderContext,metadata,binding,raster));
    binding.mesh=metadata.meshes[0];Put(renderContext,0x120,uintptr_t{1});Check(!ReadEyeRaster(renderContext,metadata,binding,raster));
    Put(renderContext,0x120,reinterpret_cast<uintptr_t>(state));Check(ReadEyeRaster(renderContext,metadata,binding,raster));
    EyeRasterCensus rasterCensus;EyeRasterReport rasterReport{};rasterCensus.Record(raster);rasterCensus.Record(raster);
    Check(rasterCensus.Copy(rasterReport));Check(rasterReport.used==1&&rasterReport.rows[0].binds==2);
    for(unsigned i=0;i<70;++i){raster.mode=i;rasterCensus.Record(raster);}rasterCensus.Fault();
    Check(rasterCensus.Copy(rasterReport));Check(rasterReport.used==64&&rasterReport.overflow==7&&rasterReport.faults==1);
    // Observer does not substitute a bind; the existing binder runs exactly once.
    Patch patch;patch.count=1;patch.bindings[0]={metadata.meshes[0],reinterpret_cast<void*>(uintptr_t{20}),0,0,
        reinterpret_cast<void*>(uintptr_t{30}),64,0,1};patch.observationData=&metadata;patch.observe=ObserveEyeRaster;
    static unsigned nativeCount=0;patch.bind=[](void* cache,uint32_t,uint32_t,void* const*,const uint32_t*,const uint32_t*){Check(cache==reinterpret_cast<void*>(uintptr_t{42}));++nativeCount;};
    Check(Enable(patch));void* cache=reinterpret_cast<void*>(uintptr_t{42});void* indirect=&cache;Put(renderContext,8,indirect);
    Descriptor bindDescriptor{0,0,0,0,patch.bindings[0].streamRecord,patch.bindings[0].mesh,nullptr};
    eyeRasterObserveTestEnabled=true;Check(BindPosition(&patch,renderContext,&bindDescriptor));Check(nativeCount==1);
    bindDescriptor.streamIndex=1;Check(!BindPosition(&patch,renderContext,&bindDescriptor));Check(nativeCount==1);
    bindDescriptor.streamIndex=0;Put(renderContext,0x120,uintptr_t{1});Check(BindPosition(&patch,renderContext,&bindDescriptor));Check(nativeCount==2);
    {// Pure world-space preparation: identity, translation, and the affine captured from a real WORLD eye draw.
        const float source[6]{-0.02226f,1.62764f,-0.06735f,0.02656f,1.62755f,-0.06902f};float out[6]{};
        const float identity[12]{1,0,0,0,0,1,0,0,0,0,1,0};TransformPositions(source,2,identity,out);
        for(int i=0;i<6;++i)Check(out[i]==source[i]);
        const float shift[12]{1,0,0,2,0,1,0,3,0,0,1,4};TransformPositions(source,2,shift,out);
        Check(out[0]==source[0]+2&&out[1]==source[1]+3&&out[2]==source[2]+4);
        const float captured[12]{0.92f,0.07f,-0.388f,2.07f,-0.015f,0.99f,0.143f,11.031f,0.394f,-0.126f,0.911f,-9.054f};
        TransformPositions(source,2,captured,out);
        for(int v=0;v<2;++v){const double x=source[3*v],y=source[3*v+1],z=source[3*v+2];
            const double e0=0.92*x+0.07*y-0.388*z+2.07,e1=-0.015*x+0.99*y+0.143*z+11.031,e2=0.394*x-0.126*y+0.911*z-9.054;
            Check(std::abs(out[3*v]-e0)<1e-4&&std::abs(out[3*v+1]-e1)<1e-4&&std::abs(out[3*v+2]-e2)<1e-4);}
        // Captured camera (2.567,12.646,-10.102): the transformed eye must be about one metre away, not twelve.
        const double dx=out[0]-2.567,dy=out[1]-12.646,dz=out[2]+10.102;Check(std::sqrt(dx*dx+dy*dy+dz*dz)<1.2);
    }
    eyeRasterObserveTestEnabled=false;
    printf("PASS: %u bounded eye-submission checks; exact field widths, flags source, type guards, owner separation and overflow\n",checks-start);
}
