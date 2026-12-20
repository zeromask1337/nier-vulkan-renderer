// Count newly observed tasks and sample the modules doing their work.
// Attach only to this lab's isolated game. Never capture registers or stacks.
#define NVR_PERF_LIBRARY
#include "samples.cpp"
#include <set>
#include <tuple>

namespace {
struct Mapping {u64 start,end;string module;};
struct Observer {
    unsigned code=0;
    u64 born=0,first=0,last=0;
    string name;
    unique_ptr<Ring> ring;
    map<string,unsigned> hits;
    unsigned skipped=0;
};
u64 birth(const string& path) {
    auto info=line(path+"/stat");
    auto end=info.find_last_of(')');
    if(end==string::npos)return 0;
    istringstream stream(info.substr(end+1));
    string field;
    // comm is field 2. starttime is field 22.
    for(unsigned i=3;i<22;i++)if(!(stream>>field))return 0;
    u64 stamp=0;
    stream>>stamp;
    return stamp;
}
vector<Mapping> mapped(const string& root){
    vector<Mapping> result;
    istringstream m(modules(root));
    string record;
    while(getline(m,record)){
        string range,offset,mod;
        istringstream row(record);
        if(!(row>>range>>offset>>mod))continue;
        if(mod!="game" && mod!="anon" && !mod.starts_with("libnvidia") &&
           !mod.starts_with("libc.") && !mod.starts_with("ntdll") &&
           mod!="d3d11.dll" && mod!="dxgi.dll" && mod!="kernelbase.dll")
            mod="other";
        auto index=range.find('-');
        result.push_back({stoull(range.substr(0,index),nullptr,16),
                          stoull(range.substr(index+1),nullptr,16),mod});
    }
    return result;
}
void finish(Observer& task,const vector<Mapping>& mappings,ostream& counts,ostream& samples,ostream& hot){
    unsigned lost=0,invalid=0,throttled=0,total=0,otherDomain=0,otherId=0,retrograde=0;
    map<pair<u64,u64>,unsigned> group;
    if(task.ring){
        task.ring->disable();task.ring->drain();
        ostringstream s,unused;
        task.ring->dump(s,unused);
        otherDomain=task.ring->nonuser;otherId=task.ring->otherid;retrograde=task.ring->retro;
        lost=task.ring->lost;
        invalid=task.ring->invalid;
        throttled=task.ring->throttled;
        total=task.ring->samples;
        istringstream events(s.str());
        string line;
        while(getline(events,line)){
            auto comma=line.find(",ip,");
            if(comma==string::npos)continue;
            u64 ip=stoull(line.substr(comma+4));
            string name="unknown";
            for(const auto& region:mappings)if(ip>=region.start && ip<region.end){
                name=region.module;break;
            }
            task.hits[name]++;
            if(name=="game" && ip>=0x140001000ull && ip<0x140c1b000ull){
                auto t=stoull(line.substr(line.find(',')+1));
                auto rva=ip-0x140000000ull;
                // Separate the verified short pause loop from nearby atomics.
                // Other code is counted by 64-byte region.
                group[{t/50000000,(rva>=0xa7e5c0 && rva<0xa7e600)?rva:(rva&~63ull)}]++;
            }
        }
    }
    counts<<task.code<<','<<task.name<<','<<task.born<<','<<task.first<<','<<task.last<<','
          <<total<<','<<lost<<','<<invalid<<','<<throttled<<','<<task.skipped<<','<<otherDomain<<','<<otherId<<','<<retrograde<<'\n';
    for(auto& [key,n]:group)hot<<task.code<<','<<key.first<<','<<key.second<<','<<n<<'\n';
    for(auto& [mod,n]:task.hits)samples<<task.code<<','<<mod<<','<<n<<'\n';
}
}
int main(int argc,char** argv)try{
    if(argc!=4)return 1;
    unsigned pid=stoul(argv[1]);
    const string root="/proc/"+to_string(pid);
    auto parent=birth(root);
    if(!parent || line(root+"/comm")!="NieRAutomata.ex" ||
        line(root+"/cgroup").find("nier-vk-game.service")==string::npos)return 2;
    string dir=argv[2];
    auto seconds=stoul(argv[3]);
    if(!seconds || seconds>240 || !fs::create_directory(dir))return 3;
    auto mapping=mapped(root);
    ofstream stats(dir+"/tasks.csv"), samples(dir+"/modules.csv"),hot(dir+"/hot.csv");
    hot<<"id,bin_50ms,game_rva_block,samples\n";
    stats<<"id,name,start_ticks,first_ns,last_ns,samples,lost,invalid,throttled,skipped,nonuser,other_id,retrograde\n";
    samples<<"id,module,samples\n";
    if(!stats || !samples || !hot)return 4;
    const auto start=now();
    const auto hz=sysconf(_SC_CLK_TCK);
    ofstream(dir+"/clock.csv")<<"mono_ns,ticks_per_second,parent_start_ticks\n"<<start<<','<<hz<<','<<parent<<'\n';
    set<unsigned> existing;
    for(auto& d:fs::directory_iterator(root+"/task"))existing.insert(stoul(d.path().filename()));
    unsigned count=0;
    map<unsigned,Observer> active;
    vector<u64> overhead;
    while(now()-start<seconds*1000000000ull){
        const auto t=now();
        if(birth(root)!=parent)throw runtime_error("private game ended");
        set<unsigned> seen;
        for(auto& d:fs::directory_iterator(root+"/task")){
            const auto tid=stoul(d.path().filename());
            if(existing.contains(tid))continue;
            seen.insert(tid);
            if(!active.contains(tid)){
                const auto name=line(d.path().string()+"/comm");
                u64 stamp=birth(d.path().string());
                if(!stamp || name.empty())continue;
                // The role is sampled once, so do not equate it with ownership.
                auto& task=active[tid];
                task.name=name=="NieRAutomata.ex"?"game":name.starts_with("dxvk")?"dxvk":"other";
                task.born=stamp;task.first=t;task.code=++count;
                try{
                    task.ring=make_unique<Ring>(pid,tid,2,997,false);
                    task.ring->enable();
                }catch(const exception&){task.ring.reset();task.skipped=1;}
            }
            auto& task=active[tid];
            task.last=t;
            if(task.ring)task.ring->drain();
        }
        for(auto it=active.begin();it!=active.end();){
            if(seen.contains(it->first)){++it;continue;}
            finish(it->second,mapping,stats,samples,hot);it=active.erase(it);
        }
        overhead.push_back(now()-t);
        this_thread::sleep_for(chrono::milliseconds(8));
    }
    for(auto& [id,task]:active)finish(task,mapping,stats,samples,hot);
    sort(overhead.begin(),overhead.end());
    cout<<count<<" observed tasks, scans "<<overhead.size()<<" scan p50/p99 us "
        <<overhead[overhead.size()/2]/1e3<<' '<<overhead[overhead.size()*99/100]/1e3<<'\n';
    return 0;
}catch(const exception& e){cerr<<e.what()<<'\n';return 5;}
