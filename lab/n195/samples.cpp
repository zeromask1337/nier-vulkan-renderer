// User-space cycle samples and scheduler transitions confined to the private game.
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>
#include <map>
#include <algorithm>
#include <cstring>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <memory>
#include <cerrno>
#include <thread>
#include <chrono>
using namespace std;
namespace fs=std::filesystem;
using u64=uint64_t;
using u32=uint32_t;
u64 now(){timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return 1000000000ull*t.tv_sec+t.tv_nsec;}
struct Sample{perf_event_header h;u64 ip;u32 pid,tid;u64 t;};
struct Switch{perf_event_header h;u32 pid,tid;u64 t;};
struct Ring {
    int fd=-1;
    u32 pid,tid;
    unsigned nonuser=0,otherid=0,retro=0;
    unsigned lost=0,invalid=0,throttled=0,samples=0,switches=0;
    perf_event_mmap_page* page=nullptr;
    size_t size=0;
    Ring(u32 p,u32 t,unsigned pages,unsigned freq,bool context=true):pid(p),tid(t){
        perf_event_attr a{};
        a.type=PERF_TYPE_HARDWARE;a.size=sizeof(a);a.config=PERF_COUNT_HW_CPU_CYCLES;
        a.disabled=1;a.exclude_kernel=1;a.exclude_hv=1;a.freq=1;a.sample_freq=freq;
        a.use_clockid=1;a.clockid=CLOCK_MONOTONIC;
        a.sample_id_all=1;a.context_switch=context;
        a.sample_type=PERF_SAMPLE_IP|PERF_SAMPLE_TID|PERF_SAMPLE_TIME;
        a.read_format=PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING;
        fd=syscall(SYS_perf_event_open,&a,t,-1,-1,PERF_FLAG_FD_CLOEXEC);
        if(fd<0)throw runtime_error("perf: "+string(strerror(errno)));
        size=(pages+1)*sysconf(_SC_PAGESIZE);
        page=(perf_event_mmap_page*)mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        if(page==MAP_FAILED){close(fd);throw runtime_error("mmap: "+string(strerror(errno)));}
    }
    void enable(){if(ioctl(fd,PERF_EVENT_IOC_ENABLE,0))throw runtime_error("enable");}
    void disable(){ioctl(fd,PERF_EVENT_IOC_DISABLE,0);}
    ~Ring(){munmap(page,size);close(fd);}
    vector<unsigned char> log;
    void drain(){
        auto head=__atomic_load_n(&page->data_head,__ATOMIC_ACQUIRE);
        auto tail=page->data_tail;
        if(head-tail>page->data_size || head<tail)throw runtime_error("ring overrun");
        auto data=(const unsigned char*)page+page->data_offset;
        while(tail<head){
            auto pos=tail%page->data_size;
            auto n=min<u64>(head-tail,page->data_size-pos);
            log.insert(log.end(),data+pos,data+pos+n);tail+=n;
        }
        __atomic_store_n(&page->data_tail,head,__ATOMIC_RELEASE);
    }
    void dump(ostream& o,ostream& stats){
        size_t pos=0;
        u64 prev=0;
        while(pos<log.size()) {
            perf_event_header h;
            if(log.size()-pos<sizeof(h))throw runtime_error("short header");
            memcpy(&h,log.data()+pos,sizeof(h));
            if(h.size<sizeof(h) || h.size>log.size()-pos)throw runtime_error("short sample");
            auto p=log.data()+pos;
            if(h.type==PERF_RECORD_SAMPLE && h.size==sizeof(Sample)){
                Sample s;memcpy(&s,p,sizeof(s));
                if(s.pid!=pid || s.tid!=tid){invalid++;otherid++;}
                else if(s.t+1000000<prev){invalid++;retro++;}
                else if((h.misc&PERF_RECORD_MISC_CPUMODE_MASK)!=PERF_RECORD_MISC_USER){
                    invalid++;nonuser++;
                }
                else {o<<tid<<','<<s.t<<",ip,"<<s.ip<<'\n';samples++;prev=s.t;}
            } else if(h.type==PERF_RECORD_SWITCH && h.size==sizeof(Switch)){
                Switch s;memcpy(&s,p,sizeof(s));
                if(s.pid!=pid || s.tid!=tid || s.t+1000000<prev)invalid++;
                else{
                    o<<tid<<','<<s.t<<','<<(h.misc&PERF_RECORD_MISC_SWITCH_OUT?
                       (h.misc&PERF_RECORD_MISC_SWITCH_OUT_PREEMPT?"preempt":"off"):"on")<<",0\n";
                    switches++;prev=s.t;
                }
            } else if(h.type==PERF_RECORD_LOST || h.type==PERF_RECORD_LOST_SAMPLES)lost++;
            else if(h.type==PERF_RECORD_THROTTLE || h.type==PERF_RECORD_UNTHROTTLE)throttled++;
            else invalid++;
            pos+=h.size;
        }
        u64 v[3]{};
        if(read(fd,v,sizeof v)!=sizeof v)throw runtime_error("read count");
        stats<<tid<<','<<v[1]<<','<<v[2]<<','<<samples<<','<<switches<<','<<invalid<<','<<lost<<','<<throttled<<'\n';
    }
};
string line(string path){
    ifstream in(path);string s;getline(in,s);return s;
}
string modules(string root){
    ifstream f(root+"/maps");
    ostringstream o;
    string s;
    while(getline(f,s)){
        istringstream in(s);
        string r,perm,off,dev,ino;
        if(!(in>>r>>perm>>off>>dev>>ino) || perm.size()<3 || perm[2]!='x')continue;
        string file;
        getline(in,file);
        auto slash=file.rfind('/');
        if(slash!=file.npos)file.erase(0,slash+1);
        else if(file.empty() || file[0]==' ')file="anon";
        if(r.starts_with("140001000-"))file="game";
        o<<r<<' '<<off<<' '<<file<<'\n';
    }return o.str();
}
#ifndef NVR_PERF_LIBRARY
int main(int argc,char** argv){
    if(argc!=4)return 1;
    unsigned pid=stoul(argv[1]);
    auto root="/proc/"+to_string(pid);
    if(line(root+"/comm")!="NieRAutomata.ex" || line(root+"/cgroup").find("nier-vk-game.service")==string::npos)return 2;
    string base=argv[2];auto seconds=stoul(argv[3]);
    if(seconds>90)return 1;
    map<unsigned,u64> t0;map<unsigned,string> names;
    for(auto& task:fs::directory_iterator(root+"/task")){
        auto tid=stoul(task.path().filename());
        string d=task.path().string()+"/";
        names[tid]=line(d+"comm");
        ifstream(d+"schedstat")>>t0[tid];
    }
    this_thread::sleep_for(chrono::milliseconds(130));
    vector<pair<u64,unsigned>> hot;
    vector<unsigned> list{pid};
    for(auto& [tid,start]:t0){
        if(tid==pid)continue;
        if(names[tid]=="dxvk-cs" || names[tid]=="dxvk-submit"){list.push_back(tid);continue;}
        if(names[tid]!="NieRAutomata.ex")continue;
        u64 end=0;
        if(ifstream(root+"/task/"+to_string(tid)+"/schedstat")>>end)hot.emplace_back(end-start,tid);
    }
    sort(hot.rbegin(),hot.rend());
    for(size_t i=0;i<min(size_t(3),hot.size());i++)list.push_back(hot[i].second);
    vector<unique_ptr<Ring>> rings;
    ofstream ts(base+"/tasks.csv");
    ts<<"tid,role\n";
    for(auto t:list){
        if(!fs::exists(root+"/task/"+to_string(t)))continue;
        try{
            rings.push_back(make_unique<Ring>(pid,t,128,1357));
            ts<<t<<','<<(pid==t?"main":names[t])<<'\n';ts.flush();
        }catch(exception& e){cerr<<t<<' '<<e.what()<<'\n';}
    }
    if(rings.empty())return 3;
    auto first=modules(root);
    for(auto& r:rings)r->enable();
    auto begin=now();
    ofstream(base+"/cpu.start")<<begin<<'\n';
    do{
        this_thread::sleep_for(chrono::milliseconds(150));
        for(auto& r:rings)r->drain();
    }while(now()-begin<seconds*1000000000ull && !fs::exists(base+"/cpu.stop"));
    for(auto& r:rings)r->disable();
    for(auto& r:rings)r->drain();
    auto last=modules(root);
    ofstream(base+"/modules")<<first;ofstream(base+"/modules_end")<<last;
    ofstream out(base+"/cycles.csv"),stats(base+"/counters.csv");
    out<<"tid,t,kind,ip\n";stats<<"tid,enabled,running,samples,switch,invalid,lost,throttle\n";
    for(auto& r:rings)r->dump(out,stats);
    cout<<"sampled "<<rings.size()<<" threads, mapping changes="<<(first!=last)<<'\n';
}
#endif
