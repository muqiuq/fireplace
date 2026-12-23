#include "purses.hpp"
#include "store.hpp"
#include "text.hpp"

#include <algorithm>
#include <iterator>
#include <istream>
#include <ostream>

Purse* Purses::find(int id) {
    for (auto& p:all) if (p.id==id) return &p;
    return nullptr;
}
const Purse* Purses::find(int id) const { return const_cast<Purses*>(this)->find(id); }
Purse* Purses::find(const std::string& key) {
    if (!key.empty()) for (auto& p:all) if (p.key==key) return &p;
    return nullptr;
}
const Purse* Purses::find(const std::string& key) const { return const_cast<Purses*>(this)->find(key); }

Purse& Purses::enroll(const std::string& key) {
    if (auto* known=find(key)) return *known;
    if (all.size()>=plenty) {
        auto old=std::find_if(all.begin(),all.end(),[&](const Purse& p) { return !p.balance && p.id!=player && !waiting(p.key); });
        if (old!=all.end()) all.erase(old);
    }
    Purse fresh;
    for (const auto& p:all) fresh.id=std::max(fresh.id,p.id);
    ++fresh.id;
    fresh.key=key;
    constexpr const char* names[]={"Henrietta","Nugget","Sir Pecks","Eggbert","Drumstick","Yolkie","Popcorn","Feathers",
        "Omelette","Cluckles","Goldie","Scramble","Peep","Waddles","Dumpling","Sunny","Pickles","Noodle","Biscuit","Tofu"};
    constexpr int kinds=int(std::size(names));
    // A second round of the same names gets numbers.
    for (int i=fresh.id-1;; ++i) {
        fresh.name=names[i%kinds];
        if (int round=i/kinds; round) fresh.name+=" "+std::to_string(round+1);
        if (std::none_of(all.begin(),all.end(),[&](const Purse& p) { return p.name==fresh.name; })) break;
    }
    all.push_back(std::move(fresh));
    return all.back();
}

Voucher* Purses::waiting(const std::string& key) {
    for (auto& v:vouchers) if (v.open && v.key==key) return &v;
    return nullptr;
}
const Voucher* Purses::waiting(const std::string& key) const { return const_cast<Purses*>(this)->waiting(key); }

void Purses::trim() {
    while (vouchers.size()>memory) {
        auto old=std::find_if(vouchers.begin(),vouchers.end(),[](const Voucher& v) { return !v.open; });
        if (old==vouchers.end()) return;
        vouchers.erase(old);
    }
}

void Purses::remove(int id) {
    if (const auto* gone=find(id))
        vouchers.erase(std::remove_if(vouchers.begin(),vouchers.end(),[&](const Voucher& v) { return v.key==gone->key; }),vouchers.end());
    all.erase(std::remove_if(all.begin(),all.end(),[&](const Purse& p) { return p.id==id; }),all.end());
}

void Purses::write(std::ostream& out) const {
    out<<"purses\t"<<personal<<'\t'<<player<<'\n';
    for (const auto& p:all)
        out<<"purse\t"<<p.id<<'\t'<<store::encode(p.key)<<'\t'<<store::encode(p.name)<<'\t'<<p.balance<<'\t'
           <<p.games<<'\t'<<p.played<<'\t'<<p.won<<'\n';
    if (serial>=0) out<<"serial\t"<<serial<<'\n';
    for (const auto& v:vouchers)
        out<<"voucher\t"<<v.open<<'\t'<<store::encode(v.key)<<'\t'<<v.code<<'\t'<<v.amount<<'\t'<<store::encode(v.date)<<'\n';
}

void Purses::read(std::istream& in,int limit) {
    constexpr long long most=1000000000000000;
    std::string row;
    while (std::getline(in,row)) {
        auto f=store::split(row,'\t');
        if (f[0]=="purses" && f.size()>=3) {
            personal=f[1]=="1";
            player=int(std::clamp(store::number(f[2]),0LL,1000000000LL));
        } else if (f[0]=="serial" && f.size()>=2) {
            serial=int(std::clamp(store::number(f[1],-1),-1LL,9999LL));
        } else if (f[0]=="voucher" && f.size()>=6) {
            Voucher v;
            v.open=f[1]!="0";
            v.key=store::decode(f[2]);
            v.code=f[3];
            v.amount=int(std::clamp(store::number(f[4]),0LL,(long long)(limit)));
            v.date=store::decode(f[5]);
            if (!v.key.empty() && !v.code.empty() && v.amount) vouchers.push_back(std::move(v));
        } else if (f[0]=="purse" && f.size()>=8) {
            Purse p;
            p.id=int(std::clamp(store::number(f[1]),0LL,1000000000LL));
            p.key=store::decode(f[2]);
            p.name=store::decode(f[3]);
            p.balance=int(std::clamp(store::number(f[4]),0LL,(long long)(limit)));
            p.games=std::clamp(store::number(f[5]),0LL,most);
            p.played=std::clamp(store::number(f[6]),0LL,most);
            p.won=std::clamp(store::number(f[7]),0LL,most);
            if (!p.id || p.key.empty() || !visibleLength(p.name,nameLimit) || find(p.id) || find(p.key)) continue;
            all.push_back(std::move(p));
        }
    }
    if (!find(player)) player=0;
}
