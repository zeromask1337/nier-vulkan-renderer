#include "point_words.inc"
std::atomic<unsigned> pointPrograms{};
// Included inside layer.cpp's anonymous namespace, after the next-layer pointers.
// Keep the application module untouched. A temporary module is needed only for
// non-inline compute stages. The game is the sole source of all original code.
std::mutex computeLock;
std::unordered_map<VkShaderModule,scan::Code> matches;
std::atomic<unsigned> shortened{0},rejected{0};
constexpr const char* testedOutput="667b293724a978aadc6adc658dd36267b92089cb77baf0c6d36c8e3da279e59f";

scan::Code candidate(const VkShaderModuleCreateInfo *p) {
    if(!p || p->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || p->flags ||
       !p->pCode) return {};
    if(tiles && p->codeSize==7384 &&
       scan::hash(p->pCode,p->codeSize/4)=="dd5056e91c4218f5226096846b5a318fcfefa0c5483ea2ba048f08626177a93c" &&
       scan::hash(pointWords,sizeof(pointWords)/4)==pointHash)
        return scan::Code(std::begin(pointWords),std::end(pointWords));
    if(p->codeSize!=7348) return {};
    if(tiles && scan::hash(p->pCode,p->codeSize/4)==scan::normal) return scan::Code(std::begin(tileWords),std::end(tileWords));
    auto words=scan::transform(p->pCode,p->codeSize/4);
    if(words.empty() || scan::hash(words.data(),words.size())!=testedOutput) return {};
    return words;
}
VkResult VKAPI_CALL CreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo *p,
        const VkAllocationCallbacks *a,VkShaderModule *out) {
    auto r=realCreateShaderModule(d,p,a,out);
    if(r==VK_SUCCESS && shortLoop && d==device && (!p->pNext || coarseMode)) {
        try {
            if (tiles && probes::namesProbe(p->pCode,p->codeSize/4)) {
                if (!ordinaryLayout()) {
                    realDestroyShaderModule(d,*out,a);
                    *out=VK_NULL_HANDLE;
                    return VK_ERROR_INITIALIZATION_FAILED;
                }
                return r;
            }
            auto words=candidate(p);
            if(!words.empty()){
                std::lock_guard lock(computeLock);
                matches.emplace(*out,std::move(words));
            }
        } catch(...) {
            ++rejected;
            if(coarseMode && !ordinaryLayout()){
                realDestroyShaderModule(d,*out,a);*out={};
                return VK_ERROR_INITIALIZATION_FAILED;
            }
        }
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
// Detect a known writer even in pipeline shapes outside the paired path.
bool hasWriter(const VkPipelineShaderStageCreateInfo& stage) {
    if(stage.module){
        std::lock_guard lock(computeLock);
        auto it=matches.find(stage.module);
        return it!=matches.end() && it->second.size()==sizeof(tileWords)/4 &&
               std::equal(it->second.begin(),it->second.end(),std::begin(tileWords));
    }
    for(auto node=static_cast<const VkBaseInStructure*>(stage.pNext);node;node=node->pNext){
        if(node->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO)continue;
        auto m=reinterpret_cast<const VkShaderModuleCreateInfo*>(node);
        if(m->codeSize==7348 && m->pCode && scan::hash(m->pCode,m->codeSize/4)==scan::normal)return true;
    }
    return false;
}
VkResult VKAPI_CALL CreateComputePipelines(VkDevice d,VkPipelineCache cache,uint32_t n,
        const VkComputePipelineCreateInfo *p,const VkAllocationCallbacks *a,VkPipeline *out) {
    auto original=[&]{return realCreateComputePipelines(d,cache,n,p,a,out);};
    if(!shortLoop || d!=device)return original();
    auto unsupported=[&]{
        if(!coarseMode || ordinaryLayout())return original();
        std::fill_n(out,n,VK_NULL_HANDLE);
        return VK_ERROR_INITIALIZATION_FAILED;
    };
    if(n!=1 || p->stage.stage!=VK_SHADER_STAGE_COMPUTE_BIT ||
       (p->flags&VK_PIPELINE_CREATE_DERIVATIVE_BIT)){
        if(coarseMode && tiles)try {
            for(uint32_t i=0;i<n;++i)if(hasWriter(p[i].stage))return unsupported();
        }catch(...){return unsupported();}
        return original();
    }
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
            if(coarseMode && tiles && info &&
               (info->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || info->flags) &&
               hasWriter(p->stage))return unsupported();
            code=candidate(info);
            if(!code.empty()) mod=*info;
        }
    } catch(...) {++rejected;return unsupported();}
    if(code.empty())return original();
    bool writer=tiles && code.size()==sizeof(tileWords)/4 &&
                          std::equal(code.begin(),code.end(),std::begin(tileWords));
    mod.codeSize=code.size()*4;
    mod.pCode=code.data();
    if(writer && coarseMode){
        auto use=[&](auto& shader){mod.pCode=shader;mod.codeSize=sizeof(shader);};
        if(coarseMode==1)use(tiles_aWords);
        else if(coarseMode==2)use(tiles_ctwoWords);
        else use(tiles_cfullWords);
    }
    if(separate){
        auto r=realCreateShaderModule(d,&mod,nullptr,&alt.stage.module);
        if(r!=VK_SUCCESS) {
            if(fatalComputeError(r))return r;
            ++rejected;
            if (writer && !ordinaryLayout()) { *out=VK_NULL_HANDLE;return r; }
            return original();
        }
    } else alt.stage.pNext=&mod;
    if (writer) {
        auto result=makePair(d,compute,out,a,original,[&](VkPipeline* fast) {
            return realCreateComputePipelines(d,cache,1,&alt,nullptr,fast);
        });
        if (separate) realDestroyShaderModule(d,alt.stage.module,nullptr);
        return result;
    }
    auto r=realCreateComputePipelines(d,cache,1,&alt,a,out);
    if(separate) realDestroyShaderModule(d,alt.stage.module,nullptr);
    if(r==VK_SUCCESS) {
        auto& counter=tiles?pointPrograms:shortened;
        if(!counter.fetch_add(1))
            std::fprintf(stderr,"NVR %s enabled (%s), output SHA-256 %s\n",
                         tiles?"point lists":"short loop",separate?"module":"inline",tiles?pointHash:testedOutput);
        return r;
    }
    if(fatalComputeError(r))return r;
    ++rejected;
    return original();
}
