// Compare each color sample independently. A negative control must change
// the image, and removing both replacements must restore the exact reference.
#pragma once
static int sampleCheck(IReplayController* r,unsigned scene,ResourceId src,
                       ResourceId positive,ResourceId negative) {
    constexpr unsigned n=2560*1440;
    r->SetFrameEvent(scene,true);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(!fb.attachments.empty(),"missing attachments");
    auto color=fb.attachments[0].resource;
    TextureDescription desc{};
    for(auto& t:r->GetTextures())if(t.resourceId==color)desc=t;
    check(desc.width==2560 && desc.height==1440 && desc.msSamp>=1 && desc.msSamp<=8,"unexpected scene");
    unsigned samples=desc.msSamp;
    std::vector<bytebuf> base;
    cout<<"variant,resource,sample,bytes,changed,sha256\n";
    auto compare=[](const char* variant,const char* name,unsigned i,const bytebuf& buf,const bytebuf& reference) {
        check(buf.size() && buf.size()==reference.size(),"inconsistent byte count");
        uint64_t diff=0;
        if(memcmp(buf.data(),reference.data(),buf.size()))
            for(size_t j=0;j<buf.size();j++) diff+=buf[j]!=reference[j];
        cout<<variant<<','<<name<<','<<i<<','<<buf.size()<<','<<diff<<','<<digest(buf.data(),buf.size()).data()<<'\n';
        cout.flush();
        return diff;
    };
    auto frames=[&](const char* mode,bool init,bool first){
        uint64_t diff=0;
        r->SetFrameEvent(scene,true);
        for(unsigned i=0;i<(first?1:samples);i++){
            auto b=r->GetTextureData(color,Subresource(0,0,i));
            check(b.size()==n*4,"short color sample");
            if(init)base.push_back(b);
            diff+=compare(mode,"scene",i,b,base[i]);
        }
        return diff;
    };

    frames("reference",true,false);
    r->ReplaceResource(src,positive);
    auto changed=frames("optimized",false,false);
    r->RemoveReplacement(src);
    r->ReplaceResource(src,negative);
    check(frames("empty",false,true)>0,"no color sensitivity");
    r->RemoveReplacement(src);
    check(!frames("restored",false,false),"unstable frame");
    r->FreeTargetResource(negative);
    r->FreeTargetResource(positive);
    return changed?3:0;
}
