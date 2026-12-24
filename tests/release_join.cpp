#define VK_NO_PROTOTYPES
#include "nier_graph.h"
#include "nvr_join.h"
using namespace dxvk;
#define force_inline inline
#define unlikely(x) (x)
#include <vulkan/vulkan.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
namespace env {
 std::string app,exe,mode;
 std::string getExeName(){return exe;}
 std::string getEnvVar(std::string_view key){
   if(key=="SteamAppId")return app;
   assert(key=="NIER_JOIN_RELEASE");
   return mode;
 }
}
struct Device {
 bool heap=false,buffer=false;
 bool canUseDescriptorHeap() const { return heap; }
 bool canUseDescriptorBuffer() const { return buffer; }
};
enum class DxvkStatCounter{CmdBarrierCount};
enum class DxvkCmdBuffer{ExecBuffer,InitBuffer};
struct DxvkCommandList {
 struct Stats {unsigned calls=0;void addCtr(DxvkStatCounter,unsigned n){calls+=n;}} m_statCounters;
 struct Store {int cmdBuffers[2]={0,1};} m_cmd;
 struct Sink {
   unsigned imageCount=0;int M=0,I=0,MI=0;VkMemoryBarrier2 mem{};VkImageMemoryBarrier2 img{};
   void vkCmdPipelineBarrier2(int,const VkDependencyInfo* p) {
     imageCount=p->imageMemoryBarrierCount;
     if(p->memoryBarrierCount)mem=*p->pMemoryBarriers;
     if(p->imageMemoryBarrierCount)img=*p->pImageMemoryBarriers;
     if(p->memoryBarrierCount&&p->imageMemoryBarrierCount)++MI;
     else if(p->memoryBarrierCount)++M;
     else ++I;
   }
 } sink;
 Sink* m_vkd=&sink; bool m_execBuffer=false;
#include "join_decl.inc"
 void init(const Device* device) {
#include "join_enable.inc"
 }
 void end(DxvkCmdBuffer cmdBuffer) {
#include "join_end.inc"
 }
 void send(const VkDependencyInfo* dependencyInfo, bool privateTransition=false,DxvkCmdBuffer cmdBuffer=DxvkCmdBuffer::ExecBuffer) {
#include "join_try.inc"
   m_statCounters.addCtr(DxvkStatCounter::CmdBarrierCount,1);nvrDrain();m_vkd->vkCmdPipelineBarrier2(0,dependencyInfo);
 }
};
#include "join_methods.inc"

static int xDummy;
static void replay(){
 using CB=DxvkCmdBuffer;
 env::app="524220";env::exe="NieRAutomata.exe";env::mode="2";
 Device device;
 unsigned restores=0,expanded=0,events=0,negatives=0;
 unsigned adjacent,n;
 VkMemoryBarrier2 last{};
 VkImageMemoryBarrier2 previous{};
 bool anchor=false;
 while(scanf("%u%u",&adjacent,&n)==2){
  ++events;
  VkMemoryBarrier2 m{};
  VkImageMemoryBarrier2 images[64]={};
  unsigned count=0;
  assert(n<=64);
  for(unsigned k=0;k<n;k++){
   unsigned x[12];
   for(auto& u:x)assert(scanf("%u",&u)==1);
   if(x[11]){
    auto& b=images[count++];
    b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask=x[0];b.dstStageMask=x[1];b.srcAccessMask=x[2];b.dstAccessMask=x[3];
    b.oldLayout=VkImageLayout(x[4]);b.newLayout=VkImageLayout(x[5]);
    b.subresourceRange={x[6],x[7],x[8],x[9],x[10]};
    b.image=reinterpret_cast<VkImage>(uintptr_t(x[11]));
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
   }else{
    m.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    m.srcStageMask=x[0];m.dstStageMask=x[1];m.srcAccessMask=x[2];m.dstAccessMask=x[3];
   }
  }
  if(adjacent && anchor && !m.sType && count==1){
   for(unsigned fault=0;fault<=18;++fault){
    DxvkCommandList c;
    c.init(&device);
    auto b=images[0];
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount=1;d.pMemoryBarriers=&last;
    c.end(CB::ExecBuffer);
    c.send(&d);
    d.memoryBarrierCount=0;d.imageMemoryBarrierCount=1;
    auto first=previous;
    if(first.image){
      // BP stores the already joined v2.9 barrier. Undo just the
      // source widening to replay its two original API inputs.
      first.srcStageMask=first.dstStageMask;
      d.pImageMemoryBarriers=&first;
      c.send(&d,true);
      first.image=nullptr;
    }
    d.pImageMemoryBarriers=&b;
    unsigned before=c.m_statCounters.calls;
    if(fault==1)b.image=previous.image;
    if(fault==2)b.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    if(fault==3)b.srcQueueFamilyIndex=1;
    if(fault==4)b.pNext=&xDummy;
    if(fault==5)d.dependencyFlags=1;
    if(fault==6)b.subresourceRange.levelCount=2;
    if(fault==7)c.nvrDrain(); // query/label/finalize
    if(fault==8)c.m_execBuffer=true;
    if(fault==9)b.srcAccessMask=0;
    if(fault==10)b.dstStageMask=0;
    if(fault==11)b.subresourceRange.baseArrayLayer=2;
    if(fault==12)b.newLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    if(fault==13)d.pNext=&xDummy;
    if(fault==14)b.dstQueueFamilyIndex=4;
    if(fault==15)b.image=nullptr;
    if(fault==16)b.oldLayout=VK_IMAGE_LAYOUT_SHARED_PRESENT_KHR;
    c.send(&d,fault!=17,fault==18?CB::InitBuffer:CB::ExecBuffer);
    c.nvrDrain();
    assert(c.sink.mem.srcAccessMask==last.srcAccessMask);
    bool merged=c.m_statCounters.calls==1 && !before;
    if(fault){if(merged)fprintf(stderr,"fault=%u event=%u\n",fault,events);assert(!merged);++negatives;}
    else if(merged){
      assert(c.sink.MI==1 && c.sink.imageCount==(previous.image?2:1));
      assert((c.sink.img.srcStageMask&last.srcStageMask)==last.srcStageMask);
      if(previous.image){assert(c.sink.img.image==previous.image);++restores;}
      else ++expanded;
    }
   }
  }
  last=m;
  previous=images[0];
  anchor=m.sType && count<=1 && nvr30::release(m) &&
    (!count || (previous.oldLayout==2 && previous.newLayout==5 && previous.dstStageMask==0x1cf8));
 }
 printf("BP %u barriers, %u restore pairs, %u singleton expansions, %u negative trials\n",events,restores,expanded,negatives);
 fflush(stdout);
 assert(events==8409 && restores==900 && expanded==969);
}

int main(int argc,char**){
 if(argc==2){replay();return 0;}
 for(bool heap:{false,true})for(bool buffer:{false,true})
 for(auto app:{"524220","0"})for(auto exe:{"NieRAutomata.exe","other"})
 for(auto mode:{"","0","1","2","other"}){
   env::app=app;env::exe=exe;env::mode=mode;
   Device device{heap,buffer};
   DxvkCommandList c;
   c.init(&device);
   assert(c.m_nvrJoin==(!heap && !buffer && env::app=="524220" &&
                         env::exe=="NieRAutomata.exe" && env::mode!="0"));
   assert(c.m_nvrExtend==(c.m_nvrJoin && env::mode!="1"));
 }
 env::app="524220";env::exe="NieRAutomata.exe";
 Device device;
 unsigned x[11], n=0;
 while(std::scanf("%x%x%x%x%x%x%x%x%x%x%x",x,x+1,x+2,x+3,x+4,x+5,x+6,x+7,x+8,x+9,x+10)==11){
  ++n;
  for(int fault=0;fault<=13;++fault){
   DxvkCommandList c;
   env::mode=fault==13?"0":"1";
   c.init(&device);
   c.end(DxvkCmdBuffer::ExecBuffer);
   VkMemoryBarrier2 m{};m.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
   m.srcStageMask=x[0];m.dstStageMask=x[1];m.srcAccessMask=x[2];m.dstAccessMask=x[3];
   VkImageMemoryBarrier2 i{};i.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
   i.srcStageMask=x[4];i.dstStageMask=x[5];i.srcAccessMask=x[6];i.dstAccessMask=x[7];
   i.oldLayout=VkImageLayout(x[8]);i.newLayout=VkImageLayout(x[9]);
   i.subresourceRange={x[10],0,1,0,1};
   i.srcQueueFamilyIndex=i.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
   VkDependencyInfo a{},b{};a.sType=b.sType=VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   a.pMemoryBarriers=&m;a.memoryBarrierCount=1;b.pImageMemoryBarriers=&i;b.imageMemoryBarrierCount=1;
   if(fault==1)a.dependencyFlags=1;
   if(fault==2)m.pNext=&x;
   if(fault==3)i.pNext=&x;
   if(fault==4)i.srcQueueFamilyIndex=0;
   if(fault==5)i.subresourceRange.layerCount=2;
   if(fault==6)i.newLayout=VK_IMAGE_LAYOUT_GENERAL;
   if(fault==7)i.srcStageMask=0;
   if(fault==8)b.pNext=&x;
   c.send(&a);m.srcAccessMask=0;
   if(fault==9)c.nvrDrain();
   if(fault==10)c.m_execBuffer=true;
   c.send(&b,fault!=11,fault==12?DxvkCmdBuffer::InitBuffer:DxvkCmdBuffer::ExecBuffer);
   c.nvrDrain();
   assert(c.m_nvrWindow==DxvkCommandList::NvrWindow::Closed);
   assert(c.sink.mem.srcAccessMask==x[2]);
   if(!fault){
    assert(c.sink.MI==1&&!c.sink.I&&!c.sink.M&&c.m_statCounters.calls==1);
    assert(c.sink.img.srcStageMask==(x[4]|x[0])&&c.sink.img.srcAccessMask==(x[6]|x[2]));
    assert(c.sink.img.dstStageMask==x[5]&&c.sink.img.dstAccessMask==x[7]);
   }else assert(!c.sink.MI&&c.sink.I==1&&c.sink.M==1&&c.m_statCounters.calls==2);
  }
 }
 assert(n==2798);
 assert(nier_graph::joinRelJoined==n && nier_graph::joinRelHeld==11*n && nier_graph::joinRelDrained==10*n);
 printf("Passed %u synthetic-private positives and %u fallback tests, %u explicit opt-outs and 80 profile checks. Mock dispatch only.\n",n,n*12,n);
}
