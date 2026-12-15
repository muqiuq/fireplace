#pragma once

#include <string>

// Count Unicode scalar values, rejecting malformed UTF-8 before it gets
// anywhere near the system text renderer.
inline int visibleLength(const std::string& text,int limit) {
    int count=0;
    bool visible=false;
    for (size_t i=0; i<text.size();) {
        unsigned char lead=text[i++];
        if (++count>limit || lead<32 || lead>=245 || (lead>=128 && lead<194)) return 0;
        int extra=lead<128 ? 0 : lead<224 ? 1 : lead<240 ? 2 : 3;
        unsigned cp=extra ? lead & (63>>extra) : lead;
        for (int j=0; j<extra; ++j) {
            if (i==text.size() || (text[i]&192)!=128) return 0;
            cp=(cp<<6)|(text[i++]&63);
        }
        if ((extra==2 && cp<0x800) || (extra==3 && cp<0x10000) ||
            (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff || (cp>=127 && cp<160)
            || cp==0x2028 || cp==0x2029) return 0;
        if (cp>32 && cp!=160 && !(cp>=0x2000 && cp<=0x200f)) visible=true;
    }
    return visible ? count : 0;
}
