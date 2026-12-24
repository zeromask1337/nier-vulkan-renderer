#define VK_NO_PROTOTYPES
#include "nier_graph.h"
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
   int M=0,I=0,MI=0;VkMemoryBarrier2 mem{};VkImageMemoryBarrier2 img{};
   void vkCmdPipelineBarrier2(int,const VkDependencyInfo* p) {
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

int main(){
 for(bool heap:{false,true})for(bool buffer:{false,true})
 for(auto app:{"524220","0"})for(auto exe:{"NieRAutomata.exe","other"})
 for(auto mode:{"","0","1"}){
   env::app=app;env::exe=exe;env::mode=mode;
   Device device{heap,buffer};
   DxvkCommandList c;
   c.init(&device);
   assert(c.m_nvrJoin==(!heap && !buffer && env::app=="524220" &&
                         env::exe=="NieRAutomata.exe" && env::mode!="0"));
 }
 env::app="524220";env::exe="NieRAutomata.exe";
 Device device;
 unsigned x[11], n=0;
 while(std::scanf("%x%x%x%x%x%x%x%x%x%x%x",x,x+1,x+2,x+3,x+4,x+5,x+6,x+7,x+8,x+9,x+10)==11){
  ++n;
  for(int fault=0;fault<=13;++fault){
   DxvkCommandList c;
   env::mode=fault==13?"0":"";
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
 printf("Passed %u synthetic-private positives and %u fallback tests, %u explicit opt-outs and 48 profile checks. Mock dispatch only.\n",n,n*12,n);
}
