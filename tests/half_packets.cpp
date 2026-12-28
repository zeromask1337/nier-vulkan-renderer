#include "particle_half.hpp"
#include <cassert>
#include <string>
using namespace nvr::particle_half;
template<class T> T h(uintptr_t n){return reinterpret_cast<T>(n);}
static std::string calls;
static bool expectTiles;
static void VKAPI_CALL draw(VkCommandBuffer,uint32_t n,uint32_t m,uint32_t first,int32_t offset,uint32_t base){
    assert(n==36 && m==1 && first==12 && offset==-6 && !base);
    calls+='d';
}
static void VKAPI_CALL bind(VkCommandBuffer,VkPipelineBindPoint,VkPipeline p){
    calls+=p==h<VkPipeline>(6)?'C':'B';
}
static void VKAPI_CALL barrier(VkCommandBuffer,const VkDependencyInfo* p){
    assert(p->memoryBarrierCount==1 && p->imageMemoryBarrierCount==1);
    auto& t=*p->pImageMemoryBarriers;
    assert(bool(t.dstStageMask&VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT)==expectTiles);
    assert(t.dstStageMask&VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    assert(t.image==h<VkImage>(9) && t.oldLayout==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL &&
           t.newLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    calls+='T';
}
int main(){
    assert(!selection(nullptr) && !selection("All") && !selection("0") && selection("1")==every);
    assert(selection("second")==2 && selection("third")==3);
    Scope s;
    VkRenderingAttachmentInfo color{};
    color.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;color.imageView=h<VkImageView>(1);
    color.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    auto ds=color;ds.imageView=h<VkImageView>(2);
    VkRenderingInfo r{};
    r.layerCount=r.colorAttachmentCount=1;r.renderArea.extent=full;
    r.pColorAttachments=&color;r.pDepthAttachment=r.pStencilAttachment=&ds;
    s.start(r);assert(s.valid && s.info.pColorAttachments==&s.color && s.color.loadOp==VK_ATTACHMENT_LOAD_OP_LOAD);
    assert(color.loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR);
    color.resolveMode=VK_RESOLVE_MODE_AVERAGE_BIT;s.start(r);assert(!s.valid);
    color.resolveMode=VK_RESOLVE_MODE_NONE;ds.storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    s.start(r);assert(!s.valid);ds.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    ds.storeOp=VK_ATTACHMENT_STORE_OP_NONE;ds.loadOp=VK_ATTACHMENT_LOAD_OP_NONE;
    s.start(r);assert(s.valid && s.depth.loadOp==VK_ATTACHMENT_LOAD_OP_NONE);
    ds.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;s.start(r);assert(!s.valid);
    ds.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;ds.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    r.renderArea.extent.width=1920;s.start(r);assert(!s.valid);r.renderArea.extent=full;
    r.flags=VK_RENDERING_SUSPENDING_BIT;s.start(r);assert(!s.valid);r.flags=0;
    setenv("NIER_PARTICLE_HALF","all",1);
    setenv("NIER_HDR","effects",1);assert(!requested());
    setenv("NIER_HDR","direct",1);assert(!requested());
    setenv("NIER_HDR","full",1);assert(requested());
    Pass p;
    VkCommandBuffer cmd=h<VkCommandBuffer>(1);
    auto c=p.local(cmd);
    assert(c);
    VkCommandBufferBeginInfo begin{};
    p.begin(cmd,&begin);assert(c->state.disabled);
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkCommandBufferAllocateInfo alloc{};
    alloc.commandPool=h<VkCommandPool>(2);alloc.commandBufferCount=1;
    p.allocate(alloc,&cmd);
    p.begin(cmd,&begin);assert(!c->state.disabled);
    auto& b=c->state;
    VkDescriptorSet sets[]={h<VkDescriptorSet>(1),h<VkDescriptorSet>(2),h<VkDescriptorSet>(3)};
    auto l=h<VkPipelineLayout>(4);
    b.bind(l,0,3,sets,1);assert(!b.sets[0]);
    b.bind(l,0,3,sets,0);
    b.cull=VK_CULL_MODE_BACK_BIT;b.depth=1;b.write=b.stencil=b.bounds=b.bias=0;
    b.op=VK_COMPARE_OP_LESS_OR_EQUAL;
    b.vp={0,1440,2560,-1440,0,1};b.sc={{0,0},full};
    auto& program=c->program;
    program.layout=l;
    assert(!b.reject(program));
    b.queries=1;assert(b.reject(program));b.queries=0;
    b.write=1;assert(b.reject(program));b.write=0;
    b.depth=0;assert(b.reject(program));b.depth=1;
    b.op=VK_COMPARE_OP_EQUAL;assert(b.reject(program));b.op=VK_COMPARE_OP_LESS_OR_EQUAL;
    b.bias=1;assert(b.reject(program));b.bias=0;
    b.stencil=1;assert(b.reject(program));b.stencil=0;
    b.vp.x=1;assert(b.reject(program));b.vp.x=0;
    program.reduced=h<VkPipeline>(5);c->scope.start(r);
    c->target=std::make_unique<Target>();
    c->target->image=h<VkImage>(9);c->target->pipeline=h<VkPipeline>(6);
    c->active=true;p.api.draw=draw;p.api.bind=bind;p.CmdPipelineBarrier2=barrier;
    p.CmdEndRendering=[](VkCommandBuffer){calls+='E';};
    p.CmdBeginRendering=[](VkCommandBuffer,const VkRenderingInfo* i){
        assert(i->pColorAttachments->loadOp==VK_ATTACHMENT_LOAD_OP_LOAD);calls+='R';
    };
    p.CmdSetViewportWithCount=[](VkCommandBuffer,uint32_t,const VkViewport* v){assert(v->height==-1440);calls+='v';};
    p.CmdSetScissorWithCount=[](VkCommandBuffer,uint32_t,const VkRect2D* sc){assert(sc->extent.width==2560);calls+='s';};
    p.CmdSetCullMode=[](VkCommandBuffer,VkCullModeFlags f){calls+=f?'b':'n';};
    p.CmdSetDepthTestEnable=[](VkCommandBuffer,VkBool32 active){assert(active);calls+='Z';};
    p.CmdBindDescriptorSets=[](VkCommandBuffer,VkPipelineBindPoint,VkPipelineLayout,uint32_t,uint32_t n,
                                  const VkDescriptorSet*,uint32_t,const uint32_t*){calls+=n==1?'1':'3';};
    p.CmdDraw=[](VkCommandBuffer,uint32_t n,uint32_t m,uint32_t first,uint32_t base){
        assert(n==(expectTiles?14400u:3u) && m==1 && !first && !base);
        calls+='F';
    };
    b.source=h<VkPipeline>(12);
    for(int j=0;j<3;++j){
        assert(p.rebind(cmd,b.source));
        assert(p.setState(cmd,&State::vp,b.vp));
        assert(p.setState(cmd,&State::sc,b.sc));
        assert(p.setState(cmd,&State::depth,VkBool32(VK_TRUE)));
        assert(p.draw(cmd,{36,1,12,-6,0}));
    }
    assert(!p.draw(cmd,{4,1,0,0,0}));
    p.finish(cmd);
    assert(calls=="dddETRCvsn1Fb3BZ" && p.composites==1 && p.redirected==3 && !c->active);
    calls.clear();c->active=true;
    expectTiles=true;
    c->target->path={true,true};
    assert(!p.setState(cmd,&State::depth,VkBool32(VK_FALSE)));
    assert(p.tiled==1 && p.shared==1);
    assert(calls=="ETRCvsn1Fb3BZ" && !c->active && !b.depth);
    assert(p.stops[Pass::newState]==1 && p.stops[Pass::otherDraw]==1);
    setenv("NIER_PARTICLE_HALF","second",1);
    Pass select;
    auto* test=select.local(cmd);
    assert(test && select.mode==2);
    test->program.reduced=h<VkPipeline>(5);
    // The disabled first run never even attempts to open a target. A
    // foreign draw starts the second run, which must check the scope.
    for(int i=0;i<2;++i)assert(!select.draw(cmd,{36,1,0,0,0}));
    assert(test->state.group==1 && !select.reasons && !select.targets);
    assert(!select.draw(cmd,{36,2,0,0,0}));
    assert(!select.draw(cmd,{36,1,0,0,0}));
    assert(test->state.group==2 && select.reasons==8192 && select.matches==3);
    p.targets=1;
    p.retire(h<VkCommandPool>(7),0,nullptr);
    assert(c->target && p.targets==1);
    p.retire(alloc.commandPool,0,nullptr);
    assert(!p.targets && !c->target);
    std::puts("PASS particle group, native restoration, guards and lifetime");
}
