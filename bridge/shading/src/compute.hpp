// Included inside layer.cpp's anonymous namespace, after the next-layer pointers.
// Keep the application module untouched. A temporary module is needed only for
// non-inline compute stages. The game is the sole source of all original code.
bool shortLoop=false;
std::mutex computeLock;
std::unordered_map<VkShaderModule,scan::Code> matches;
std::atomic<unsigned> shortened{0},rejected{0};
constexpr const char* testedOutput="667b293724a978aadc6adc658dd36267b92089cb77baf0c6d36c8e3da279e59f";

scan::Code candidate(const VkShaderModuleCreateInfo *p) {
    if(!p || p->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || p->flags ||
       !p->pCode || p->codeSize!=7348) return {};
    if(tiles && scan::hash(p->pCode,p->codeSize/4)==scan::normal) return scan::Code(std::begin(tileWords),std::end(tileWords));
    auto words=scan::transform(p->pCode,p->codeSize/4);
    if(words.empty() || scan::hash(words.data(),words.size())!=testedOutput) return {};
    return words;
}
VkResult VKAPI_CALL CreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo *p,
        const VkAllocationCallbacks *a,VkShaderModule *out) {
    auto r=realCreateShaderModule(d,p,a,out);
    if(r==VK_SUCCESS && shortLoop && d==device && !p->pNext) {
        try {
            auto words=candidate(p);
            if(!words.empty()){
                std::lock_guard lock(computeLock);
                matches.emplace(*out,std::move(words));
            }
        } catch(...) {++rejected;}
    }
    return r;
}
void VKAPI_CALL DestroyShaderModule(VkDevice d,VkShaderModule m,const VkAllocationCallbacks *a) {
    if(shortLoop && d==device){
        std::lock_guard lock(computeLock);
        matches.erase(m);
    }
    realDestroyShaderModule(d,m,a);
}
bool fatalComputeError(VkResult r) {
    return r==VK_ERROR_DEVICE_LOST || r==VK_ERROR_OUT_OF_HOST_MEMORY || r==VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
VkResult VKAPI_CALL CreateComputePipelines(VkDevice d,VkPipelineCache cache,uint32_t n,
        const VkComputePipelineCreateInfo *p,const VkAllocationCallbacks *a,VkPipeline *out) {
    auto original=[&]{return realCreateComputePipelines(d,cache,n,p,a,out);};
    if(!shortLoop || d!=device || n!=1 || p->stage.stage!=VK_SHADER_STAGE_COMPUTE_BIT ||
        (p->flags&VK_PIPELINE_CREATE_DERIVATIVE_BIT)) return original();
    auto alt=*p;
    VkShaderModuleCreateInfo mod{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,nullptr,0,0,nullptr};
    bool separate=bool(p->stage.module);
    scan::Code code;
    try {
        if(separate) {
            std::lock_guard lock(computeLock);
            auto it=matches.find(p->stage.module);
            if(it!=matches.end()) code=it->second;
        } else {
            auto info=static_cast<const VkShaderModuleCreateInfo*>(p->stage.pNext);
            code=candidate(info);
            if(!code.empty()) mod=*info;
        }
    } catch(...) {++rejected;return original();}
    if(code.empty())return original();
    mod.codeSize=code.size()*4;
    mod.pCode=code.data();
    if(separate){
        auto r=realCreateShaderModule(d,&mod,nullptr,&alt.stage.module);
        if(r!=VK_SUCCESS) {
            if(fatalComputeError(r))return r;
            ++rejected;
            return original();
        }
    } else alt.stage.pNext=&mod;
    auto r=realCreateComputePipelines(d,cache,1,&alt,a,out);
    if(separate) realDestroyShaderModule(d,alt.stage.module,nullptr);
    if(r==VK_SUCCESS) {
        if(!shortened.fetch_add(1))
            std::fprintf(stderr,"NieR %s enabled (%s), output SHA-256 %s\n",tiles?"tiles":"short loop",separate?"module":"inline",tiles?tileHash:testedOutput);
        return r;
    }
    if(fatalComputeError(r))return r;
    ++rejected;
    return original();
}
