#include "lettering.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    using namespace lettering;
    auto letters=splitLetters(u8"Boö e\u0301!");
    check(letters==std::vector<std::string>({"B","o",u8"ö"," ",u8"e\u0301","!"}),
          "Unicode letters and spaces");
    check(beat(0,0,1).index==-1 && beat(6,8,0).index==-1,"empty or expired message");
    for (int i=0; i<40; ++i) {
        float time=(i+0.5f)/40;
        auto b=beat(40,time,1-time);
        check(b.index==i && b.phase>0.49f && b.phase<0.51f,"shortest duration");
    }
    check(beat(6,7.9f,0.1f).index==5,"last letter");
    check(beat(6,7.5f,7.5f).index==6,"repeat from the beginning");
    check(beat(6,7.4f,0.1f).index==5 && beat(6,0.55f,0.05f).index==5,
          "last letter in fractional appearances");
    auto mask=rasterize("A",Effect::Flames);
    check(mask.size()==size_t(height*maskWidth(Effect::Flames)) &&
          *std::max_element(mask.begin(),mask.end())>200,"single letter raster");
    auto space=rasterize(" ",Effect::Flames);
    check(*std::max_element(space.begin(),space.end())==0,"word gap");
    check(line("1’000",40).width>line("1000",40).width,"line of text");
    check(line("\xe2",40).height==56,"broken text doesn’t crash");
    std::cout<<"Lettering tests passed\n";
}
