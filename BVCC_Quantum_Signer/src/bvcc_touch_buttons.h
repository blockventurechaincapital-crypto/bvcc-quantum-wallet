#pragma once
#include <stdint.h>
namespace bvcc_touch {
constexpr uint32_t HOLD_MS=300, RELEASE_MS=50, MAX_GAP_MS=100;
struct Event { int action; bool accepted; };
class PressState {
    bool armed=false, down=false, releasing=false, critical=false;
    int candidate=0;
    uint32_t started=0, last=0, releaseAt=0;
public:
    void reset(uint32_t now) {
        armed=down=releasing=critical=false; candidate=0;
        started=last=releaseAt=now;
    }
    int active() const { return candidate; }
    bool qualified() const { return candidate && critical && uint32_t(last-started)>=HOLD_MS; }
    Event poll(uint32_t now,bool contact,int button,bool important) {
        if(contact) {
            if(!down) {
                down=true; releasing=false; candidate=armed?button:0;
                critical=important; started=last=now; armed=false;
            } else {
                if(releasing || button!=candidate || uint32_t(now-last)>=MAX_GAP_MS) candidate=0;
                releasing=false; last=now;
            }
        } else if(down) {
            if(!releasing) {
                if(uint32_t(now-last)>=MAX_GAP_MS) candidate=0;
                releasing=true; releaseAt=now;
            } else if(uint32_t(now-releaseAt)>=RELEASE_MS) {
                Event e={candidate,candidate!=0 && (!critical || qualified())};
                reset(now); armed=true; return e;
            }
        } else if(uint32_t(now-releaseAt)>=RELEASE_MS) armed=true;
        return {0,false};
    }
};
}
