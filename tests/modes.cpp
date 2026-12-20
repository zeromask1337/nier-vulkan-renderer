#include "../temporal/modes.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

int main() {
    using namespace dxvk::nvr_fsr;
    auto put=[](const char* k,const char* s){ assert(::setenv(k,s,1)==0); };
    put("NIER_FSR","balanced");
    put("SteamAppId","0");
    put("NIER_SCENE","1");
    assert(!select());
    put("SteamAppId","524220");
    put("NIER_SCENE","0");
    assert(!select());
    put("NIER_SCENE","1");
    for(auto invalid:{"","YES","Quality","0","off","AA","custom","balanced "}) {
        put("NIER_FSR",invalid);
        assert(!select() && !select().matches(0,0));
    }
    put("NIER_FSR","balanced");
    assert(select().matches(1504,848) && !select().matches(1504,850));
    put("NIER_FSR","quality");
    assert(select().matches(1712,960) && !select().matches(1706,960));
    put("NIER_FSR","performance");
    assert(select().matches(1280,720) && !select().matches(1920,1080));
}
