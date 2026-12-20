// Specialize a known shader for the light lists excluded by the current draw.
#pragma once
#include <spirv/unified1/spirv.hpp>
#include <vector>
#include <cstring>
#include <cstdint>
namespace dxvk::nier::scope {
using W=uint32_t;
int remove(std::vector<W>& c,unsigned bits) {
 using namespace spv;
 int done=0;
 W point=0,object=0,spot=0,texel=0,uint=0,zero=0,sentinel=0;
 if(c.size()<8 || c[0]!=MagicNumber)return 0;
 for(size_t p=5;p<c.size();){
  W k=c[p]>>16, op=c[p]&65535;
  if(!k || k>c.size()-p) return 0;
  auto t=c.data()+p;
  if(op==OpName && k==3 && !memcmp(t+2,"t21",4))point=t[1];
  if(op==OpName && k==3 && !memcmp(t+2,"t22",4))spot=t[1];
  if(op==OpTypeInt && k==4 && t[2]==32&&!t[3])uint=t[1];
  if(op==OpConstant && k==4 && t[1]==uint){
   if(t[3]==0) zero=t[2];
   if(t[3]==65535) sentinel=t[2];
  }
  if(op==OpLoad && k>=4 && t[3]==point)object=t[2];
  if(op==OpImageFetch&&k>=5 && t[3]==object)texel=t[2];
  if((bits&1) && op==OpCompositeExtract && k==5 && t[3]==texel && t[1]==uint && sentinel && !t[4]){
   done|=1;
   t[0]=(4u<<16)|OpCopyObject;t[3]=sentinel;t[4]=(1u<<16)|OpNop;
  }
  if((bits&2) && op==OpArrayLength && k==5 && t[3]==spot && t[1]==uint && zero){
   done|=2;
   t[0]=(4u<<16)|OpCopyObject;t[3]=zero;t[4]=(1u<<16)|OpNop;
  }
  p+=k;
 }
 return done;
}
}
