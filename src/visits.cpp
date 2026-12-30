#include "visits.hpp"
#include "store.hpp"

#include <algorithm>
#include <cctype>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <sys/random.h>
#include <unistd.h>

const char* Wager::name_of(State state) {
    constexpr const char* names[]={"asked","accepted","running","finished","void"};
    return names[int(state)];
}

namespace visits {
void write(std::ostream& out,const std::vector<Wager>& all) {
    for (const auto& w:all) if (w.state==Wager::State::Running || w.state==Wager::State::Finished)
        out<<"wager\t"<<w.id<<'\t'<<w.visit<<'\t'<<(w.roulette ? "roulette" : "slot")<<'\t'<<Wager::name_of(w.state)<<'\t'<<w.bet<<'\t'<<w.win
           <<'\t'<<store::encode(w.on)<<'\t'<<store::encode(w.result)<<'\t'<<store::encode(w.name)<<'\n';
}

void read(std::istream& in,std::vector<Wager>& all,Unit& unit) {
    constexpr long long most=2000000000;
    std::string row;
    while (std::getline(in,row)) {
        auto f=store::split(row,'\t');
        if (f[0]=="unit" && f.size()>=4) {
            unit.price=int(std::clamp(store::number(f[1]),0LL,most));
            unit.before=f[2]=="1";
            unit.symbol=store::decode(f[3]);
        } else if (f[0]=="wager" && f.size()>=10 && f[1].size()==32) {
            Wager w;
            w.id=f[1];
            w.visit=f[2];
            w.roulette=f[3]=="roulette";
            w.state=Wager::State::Finished;
            w.written=f[4]=="finished";
            w.bet=int(std::clamp(store::number(f[5]),0LL,most));
            w.win=int(std::clamp(store::number(f[6]),0LL,most));
            w.on=store::decode(f[7]);
            w.result=store::decode(f[8]);
            w.name=store::decode(f[9]);
            all.push_back(std::move(w));
        }
    }
}

std::string secret(int digits) {
    std::string value;
    while (int(value.size())<digits) {
        unsigned char bytes[32];
        if (getentropy(bytes,sizeof(bytes))!=0) throw std::runtime_error("No system entropy");
        for (unsigned char c:bytes) for (int half:{c>>4,c&15}) value+="0123456789abcdef"[half];
    }
    value.resize(size_t(digits));
    return value;
}

bool uuid(const std::string& text) {
    if (text.size()!=36) return false;
    for (size_t i=0; i<text.size(); ++i) {
        bool dash=i==8 || i==13 || i==18 || i==23;
        if (dash ? text[i]!='-' : !std::isxdigit(static_cast<unsigned char>(text[i]))) return false;
    }
    return true;
}

bool address(const std::string& text) {
    size_t scheme=text.rfind("http://",0)==0 ? 7 : text.rfind("https://",0)==0 ? 8 : 0;
    if (!scheme || text.size()>1000 || text.size()==scheme || text[scheme]=='/') return false;
    return std::all_of(text.begin(),text.end(),[](unsigned char c) { return c>32 && c<127 && c!='"' && c!='<' && c!='>' && c!='\\' && c!='`'; });
}
}
