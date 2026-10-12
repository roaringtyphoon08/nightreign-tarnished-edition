void RunWorldFacialPoseTests(){
    const auto start=checks;
    for(uint32_t body=0;body<2;++body){
        WorldFixture f(body);alignas(16) unsigned char wrapper[0x140]{},model[0x100]{},resource[0x600]{},provider[0xa0]{};
        alignas(16) unsigned char nodes[491*0x40]{};alignas(16) facepose::Affine matrices[181]{};
        for(auto& m:matrices)m={{1,0,0,5,0,1,0,6,0,0,1,7}};
        f.owner.parentModel=reinterpret_cast<uintptr_t>(wrapper);Put(f.actor,0x58,f.owner.parentModel);
        Put(wrapper,0x10,reinterpret_cast<uintptr_t>(model));Put(wrapper,0x120,reinterpret_cast<uintptr_t>(provider));
        Put(model,0,base+0x2c932b8);Put(model,0x70,reinterpret_cast<uintptr_t>(resource));
        Put(resource,0x4e0,uint16_t{181});Put(resource,0x4e2,uint16_t{491});Put(resource,0x4e8,reinterpret_cast<uintptr_t>(nodes));
        Put(provider,0,base+0x2c8fd20);Put(provider,0x68,reinterpret_cast<uintptr_t>(resource)+0x4e0);
        Put(provider,0x78,f.owner.actor+0x688);Put(provider,0x80,reinterpret_cast<uintptr_t>(matrices));
        Check(WorldLocalFacialProvider(f.actor,provider));
        Check(!WorldLocalFacialProvider(f.actor,model));
        Check(!WorldLocalFacialProvider(nullptr,provider));
        Check(!WorldLocalFacialProvider(f.actor,nullptr));
        Put(wrapper,0x120,uintptr_t{0});Check(!WorldLocalFacialProvider(f.actor,provider));Put(wrapper,0x120,reinterpret_cast<uintptr_t>(provider));
        Put(f.actor,0,base+0x2c98210);Check(!WorldLocalFacialProvider(f.actor,provider));Put(f.actor,0,base+0x2c307f8);
        Put(f.actor,0x58,uintptr_t{1});Check(!WorldLocalFacialProvider(f.actor,provider));Put(f.actor,0x58,f.owner.parentModel);
        Put(nodes,79*0x40+0x20,reinterpret_cast<uintptr_t>(u"Head"));
        for(const auto& b:facepose::reference::Bones){Put(nodes,b.index*0x40+0x20,reinterpret_cast<uintptr_t>(b.name));Put(nodes,b.index*0x40+0x2c,static_cast<int16_t>(b.parent));}
        const auto before=std::vector<uint8_t>(reinterpret_cast<uint8_t*>(matrices),reinterpret_cast<uint8_t*>(matrices)+sizeof(matrices));
        alignas(16) facepose::Affine output=matrices[80];const auto original=output;
        Check(WorldCorrectFacialGet(f.owner,provider,&output,80));
        Check(output.value[3]!=original.value[3]);for(size_t i=0;i<12;++i)if(i%4!=3)Check(output.value[i]==original.value[i]);
        Check(!memcmp(matrices,before.data(),sizeof(matrices)));
        for(uint32_t index:{79u,86u,100u}){output=original;Check(!WorldCorrectFacialGet(f.owner,provider,&output,index));Check(!memcmp(&output,&original,48));}
        auto owner=f.owner;owner.heroId=1;Check(!WorldCorrectFacialGet(owner,provider,&output,80));
        owner=f.owner;owner.editorActive=true;Check(!WorldCorrectFacialGet(owner,provider,&output,80));
        Check(!WorldCorrectFacialGet(f.owner,provider,&matrices[80],80));Check(!memcmp(matrices,before.data(),sizeof(matrices)));
        Put(provider,0x78,uintptr_t{1});Check(!WorldCorrectFacialGet(f.owner,provider,&output,80));Put(provider,0x78,f.owner.actor+0x688);
        Put(nodes,84*0x40+0x2c,int16_t{78});Check(!WorldCorrectFacialGet(f.owner,provider,&output,80));Put(nodes,84*0x40+0x2c,int16_t{79});
        Put(nodes,81*0x40+0x20,reinterpret_cast<uintptr_t>(u"Wrong"));Check(!WorldCorrectFacialGet(f.owner,provider,&output,80));
        Check(!memcmp(matrices,before.data(),sizeof(matrices)));
    }
    printf("PASS %u scoped world facial getter checks\n",checks-start);
}
