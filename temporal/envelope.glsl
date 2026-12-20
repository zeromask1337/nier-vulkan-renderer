// Bounded YCoCg working space. Inverse scale restores linear scene HDR.
vec3 encode(vec3 rgb) {
    float rb=.5*(rgb.r+rgb.b);
    float y=.5*(rb+rgb.g);
    return vec3(y,.5*(rgb.r-rgb.b),rgb.g-y)/(1.+y);
}
vec3 decode(vec3 c) {
    float rb=c.x-c.z;
    return vec3(rb+c.y,c.x+c.z,rb-c.y)/max(1.-c.x,1./65536.);
}
vec3 loadColor(ivec2 p){
    return encode(texelFetch(hdr,clamp(p,ivec2(0),textureSize(hdr,0)-1),0).rgb);
}
#ifndef SHARED
#define SHARED 0
#endif
#if SHARED
shared vec3 tile[100];
#define SAMPLE(X,Y) tile[idx+(X)+10*(Y)]
#else
#define SAMPLE(X,Y) loadColor(p+ivec2(X,Y))
#endif

void envelope(ivec2 p,int idx,out vec3 lo,out vec3 hi,out vec3 low,out vec3 high,
              out vec3 crossSum,out vec3 a,out vec3 b,out vec3 c,out vec3 d,out vec3 e,
              out vec3 f,out vec3 g,out vec3 h,out vec3 i){
    a=SAMPLE(-1,-1); b=SAMPLE(0,-1); c=SAMPLE(1,-1);
    d=SAMPLE(-1,0); e=SAMPLE(0,0); f=SAMPLE(1,0);
    g=SAMPLE(-1,1); h=SAMPLE(0,1); i=SAMPLE(1,1);
    low=min(min(min(a,b),min(c,d)),min(e,min(min(f,g),min(h,i))));
    high=max(max(max(a,b),max(c,d)),max(e,max(max(f,g),max(h,i))));
    crossSum=b+d+f+h;
    vec3 mean=(a+c+e+g+i+crossSum)*(1./9.);
    mean=clamp(mean,low,high); // preserve an ordered box even for nearly constant patches
    vec3 sq=(a*a+b*b+c*c+d*d+e*e+f*f+g*g+h*h+i*i)*(1./9.);
    vec3 sigma=sqrt(max(vec3(0),sq-mean*mean));
    lo=max(low,mean-1.65*sigma); hi=min(high,mean+1.65*sigma);
}
