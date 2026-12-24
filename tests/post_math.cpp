// CPU oracles. No Vulkan library, device, timing or RenderDoc replay.
#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <vector>
namespace fs=std::filesystem;
using namespace std;
using Pixel=array<float,3>;
template<class T> vector<T> readData(fs::path p){
    size_t n=fs::file_size(p);
    vector<T> v(n/sizeof(T));
    assert(n%sizeof(T)==0 && ifstream(p,ios::binary).read((char*)v.data(),n));
    return v;
}
float sat(float x){return clamp(x,0.f,1.f);}
int byteOf(float x){return int(nearbyint(sat(x)*255.));}
int srgb(float x){return byteOf(x<=0.0031308f?x*12.92f:1.055f*pow(sat(x),1/2.4f)-.055f);}
struct Diff {
    double worst=0;
    int linear=0,display=0;
    uint64_t count=0,changed=0;
    void add(float a,float b){
        assert(isfinite(a) && isfinite(b) && (a==0 || b==0 || signbit(a)==signbit(b)));
        ++count;
        if(a==b)return;
        worst=max(worst,abs(double(a)-b));
        int delta=abs(byteOf(a)-byteOf(b));
        linear=max(linear,delta);
        changed+=delta!=0;
        display=max(display,abs(srgb(a)-srgb(b)));
    }
    void report(const char* label) const {
        printf("%s comparisons=%llu max_abs=%.9g R8_max=%d R8_changed=%llu sRGB8_max=%d\n",
            label,(unsigned long long)count,worst,linear,(unsigned long long)changed,display);
        assert(worst<=1./255 && linear<=1 && display<=1);
    }
};
float upsample(const array<float,4>& q,int parity,float d,bool fast){
    if(d>.00499004964f)return 1;
    float x=parity&1,y=parity>>1;
    float a=2*y+1,b=2*x+1,c=3-2*x,e=3-2*y;
    float inv=fast?1.f:1.f/(abs(d)+1.00000004e-36f);
    float n=fma(e*c*inv,q[3],fma(b*e*inv,q[2],fma(a*b*inv,q[0],q[1]*(inv*(a*c)))));
    return fast?n*.0625f:n/fma(e*c,inv,fma(b*e,inv,fma(a*b,inv,inv*(a*c))));
}
float dot3(Pixel a,Pixel b){return fma(a[2],b[2],fma(a[1],b[1],a[0]*b[0]));}
// Captured full depth -> R12 minimum -> R13 red -> two rounded R8
// blurs -> R16. Use a single coarse derivative basis per quad.
void ao(const fs::path& slots,const string& prefix,Diff& up){
    const auto full=readData<float>(slots/(prefix+"-t0.dat"));
    const auto c=readData<float>(slots/"ao52v/private/7213-4-1-2.dat");
    auto cb=readData<float>(slots/(prefix+"-5-1-0.dat"));
    auto z=readData<float>(slots/(prefix+"-5-1-3.dat"));
    float px=cb[16],py=cb[21],r=c[0],r3=r*r*r;
    constexpr int w=1280,h=720,n=w*h;
    assert(full.size()==4*n && px>.5f && py>.5f);
    vector<float> d(n);
    vector<Pixel> pos(n);
    vector<float> outputs(n);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        int i=x+y*w,j=2*x+4*w*y;
        d[i]=min({full[j],full[j+1],full[j+2*w],full[j+2*w+1]});
        float p=fma(d[i],z[1],z[0]);
        pos[i]={p*(fma((x+.5f)/w,2.f,-1.f)/px),p*(fma((y+.5f)/h,-2.f,1.f)/py),-p};
    }
    auto index=[](int x,int y){return clamp(y,0,h-1)*w+clamp(x,0,w-1);};
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        int i=x+y*w;
        if(d[i]>c[12]){
            outputs[i]=1;continue;
        }
        int j=(x&~1)+(y&~1)*w;
        Pixel dx{},dy{};
        for(int k=0;k<3;++k){
            dx[k]=pos[j+1][k]-pos[j][k];
            dy[k]=pos[j+w][k]-pos[j][k];
        }
        Pixel normal{fma(dy[1],dx[2],-dx[1]*dy[2]),fma(dy[2],dx[0],-dx[2]*dy[0]),
                     fma(dy[0],dx[1],-dx[0]*dy[1])};
        float inv=1/sqrt(dot3(normal,normal));
        for(auto& a:normal)a*=inv;
        float start=fma(c[4],float((x&7)^(y&7)),float((x&7)*(y&7))*c[5]);
        float radius=px*w*r*.5f/-pos[i][2];
        float sum=0,first=0,weight=0;
        constexpr float taps[]={.0454545468f,.13636364f,.227272734f,.318181813f,.409090936f,
                              .5f,.590909123f,.681818187f,.772727311f,.863636374f,.954545498f};
        for(int t=0;t<11;++t){
            float a=fma(c[8],taps[t],start),l=radius*taps[t];
            float u=fma(l,cos(a),x+.5f)/w,v=fma(l,sin(a),y+.5f)/h;
            float p=fma(d[index(int(floor(u*w)),int(floor(v*h)))],z[1],z[0]);
            float xx=fma(u,2.f,-1.f),yy=fma(v,-2.f,1.f);
            {
                Pixel delta{fma(p,xx/px,-pos[i][0]),
                            fma(p,yy/py,-pos[i][1]),-pos[i][2]-p};
                float q=dot3(delta,delta);
                float fade=fmax(0.f,fma(r,r,-q));
                float a3=fade*(fade*fade);
                float factor=fmax((dot3(delta,normal)-c[6])/(q+c[7]),0.f);
                // The first Fma adds the already rounded second tap.
                if(t==0){first=a3;weight=factor;}
                else if(t==1)sum=fma(first,weight,a3*factor);
                else sum=fma(a3,factor,sum);
            }
        }
        float base=fma(-(sum/(r3*r3)*c[1]),1/11.f,c[11]);
        float out=fma(sat((c[12]-d[i])*c[14]),max(base,c[13])-1,1.f);
        outputs[i]=byteOf(out)/255.f;
    }
    auto& buf=outputs;
    for(int pass=0;pass<2;++pass){
        vector<float> old=buf;
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            float sum=old[index(x,y)];
            for(int k=-4;k<=3;++k)if(k)sum+=old[index(x+pass*k,y+(1-pass)*k)];
            buf[index(x,y)]=byteOf(sum*.125f)/255.f;
        }
    }
    for(int y=0;y<2*h;++y)for(int x=0;x<2*w;++x){
        int parity=(x&1)+2*(y&1);
        int sx=(x+1)/2-1,sy=(y+1)/2-1;
        auto sample=[&](auto& buf,bool fast){
            return upsample({buf[index(sx,sy)],buf[index(sx+1,sy)],buf[index(sx,sy+1)],
                             buf[index(sx+1,sy+1)]},parity,full[x+2*w*y],fast);
        };
        up.add(sample(outputs,false),sample(outputs,true));
    }
}
Pixel unpack(uint32_t w){
    auto f=[](unsigned x,unsigned mantissa){
        unsigned e=x>>mantissa,m=x&((1u<<mantissa)-1);
        assert(e<31);
        return ldexp(float(m+(e?1u<<mantissa:0)),int(max(1u,e))-15-int(mantissa));
    };
    return {f(w&2047,6),f((w>>11)&2047,6),f(w>>22,5)};
}
Pixel contour(Pixel c,Pixel n,Pixel s,Pixel e,Pixel w,bool quick){
    auto lum=[](Pixel p){return dot3(p,{.25f,.625f,.125f});};
    float a=lum(n),b=lum(s),d=lum(e),f=lum(w),l=lum(c);
    if(quick && !(abs(a-b)>max(.012f,max(a,b)*.1125f)))return c;
    float hi=max({l,a,b,d,f}),range=max(.001f,hi-min({l,a,b,d,f}));
    float weight=sat((min(abs(a-b),abs(d-f))-max(hi*.1125f,.012f))*2/range);
    float k=.56f*weight*min(1.f,(.13f+l*2)/range);
    for(unsigned j=0;j<3;++j)c[j]=fma(k,(n[j]+s[j]+e[j]+w[j])*.25f-c[j],c[j]);
    return c;
}
void hdr(fs::path dir){
    auto color=readData<uint32_t>(dir/"8510-t1.dat");
    constexpr int w=2560,h=1440;
    vector<Pixel> rgb;
    for(auto v:color)rgb.push_back(unpack(v));
    assert(rgb.size()==w*h);
    Diff edge;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        auto i=x+y*w;
        auto tap=[&](int a,int b){return rgb[clamp(a,0,w-1)+w*clamp(b,0,h-1)];};
        auto pixel=[&](bool fast){return contour(rgb[i],tap(x,y-1),tap(x,y+1),tap(x+1,y),tap(x-1,y),fast);};
        auto a=pixel(false),b=pixel(true);
        assert(a==b);
        for(int k=0;k<3;++k)edge.add(a[k],b[k]);
    }
    edge.report("R50 packed scene");
}
// Stress the upsample kernel with captured full-resolution AO bytes
// and depth from another capture. These are not paired R16 input dumps.
void capturedBytes(const fs::path& slots){
    auto ao8=readData<uint8_t>(slots/"light21/private/10170-t17.dat");
    auto d=readData<float>(slots/"ill/private/4290-t0.dat");
    constexpr int w=2560,h=1440;
    assert(ao8.size()==w*h && d.size()==w*h);
    Diff diff;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        int next=min(w-1,x+1),row=y*w,below=min(y+1,h-1)*w;
        array<float,4> q={ao8[row+x]/255.f,ao8[row+next]/255.f,ao8[below+x]/255.f,ao8[below+next]/255.f};
        for(int p=0;p<4;++p)diff.add(upsample(q,p,d[row+x],false),upsample(q,p,d[row+x],true));
    }
    diff.report("R16 independent R8 stress");
}
void synthetic(){
    mt19937 rng(292);
    Diff edge;
    auto pixel=[&]{
        unsigned r=rng()%(31*64),g=rng()%(31*64),b=rng()%(31*32);
        return unpack(r|(g<<11)|(b<<22));
    };
    for(int i=0;i<200000;++i){
        auto c=pixel(),n=pixel(),s=pixel(),e=pixel(),w=pixel();
        if(i%3==0)s=n;
        if(i%3==1)for(int k=0;k<3;++k)s[k]=nextafter(n[k]*.8875f,i%2?INFINITY:0.f);
        auto a=contour(c,n,s,e,w,false),b=contour(c,n,s,e,w,true);
        for(int k=0;k<3;++k)edge.add(a[k],b[k]);
    }
    edge.report("R50 synthetic HDR");
}
int main(int argc,char** argv){
    assert(argc==2);
    fs::path slots=argv[1];
    synthetic();
    hdr(slots/"motion2/private");
    capturedBytes(slots);
    Diff up;
    for(auto path:{"ill/private/4290","ic/private/2594","ip/private/2442","is/private/4448"})
        ao(slots,path,up);
    up.report("R16 reconstructed AO");
}
