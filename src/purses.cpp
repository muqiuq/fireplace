#include "purses.hpp"
#include "store.hpp"
#include "text.hpp"

#include <algorithm>
#include <iterator>
#include <istream>
#include <ostream>

bool Purse::owns(const std::string& key) const { return std::find(keys.begin(),keys.end(),key)!=keys.end(); }

Purse* Purses::find(int id) {
    for (auto& p:all) if (p.id==id) return &p;
    return nullptr;
}
const Purse* Purses::find(int id) const { return const_cast<Purses*>(this)->find(id); }
Purse* Purses::find(const std::string& key) {
    if (!key.empty()) for (auto& p:all) if (p.owns(key)) return &p;
    return nullptr;
}
const Purse* Purses::find(const std::string& key) const { return const_cast<Purses*>(this)->find(key); }

Purse& Purses::enroll(const std::string& key) {
    if (auto* known=find(key)) return *known;
    if (all.size()>=plenty) {
        auto old=std::find_if(all.begin(),all.end(),[&](const Purse& p) {
            return !p.balance && !p.pending && p.id!=player && !p.owns(admin) &&
                std::none_of(vouchers.begin(),vouchers.end(),[&](const Voucher& v) { return v.purse==p.id; });
        });
        if (old!=all.end()) all.erase(old);
    }
    Purse fresh;
    for (const auto& p:all) fresh.id=std::max(fresh.id,p.id);
    ++fresh.id;
    fresh.keys={key};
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

Voucher* Purses::waiting(int id) {
    for (auto& v:vouchers) if (v.open && v.purse==id) return &v;
    return nullptr;
}
const Voucher* Purses::waiting(int id) const { return const_cast<Purses*>(this)->waiting(id); }

void Purses::trim() {
    while (vouchers.size()>memory) {
        auto old=std::find_if(vouchers.begin(),vouchers.end(),[](const Voucher& v) { return !v.open; });
        if (old==vouchers.end()) return;
        vouchers.erase(old);
    }
}

void Purses::remove(int id) {
    vouchers.erase(std::remove_if(vouchers.begin(),vouchers.end(),[&](const Voucher& v) { return v.purse==id; }),vouchers.end());
    all.erase(std::remove_if(all.begin(),all.end(),[&](const Purse& p) { return p.id==id; }),all.end());
}

void Purses::fuse(int from,int into) {
    const auto* old=find(from);
    auto* both=find(into);
    if (!old || !both || old==both) return;
    both->keys.insert(both->keys.end(),old->keys.begin(),old->keys.end());
    both->balance+=old->balance;
    both->pending+=old->pending;
    both->games+=old->games;
    both->played+=old->played;
    both->won+=old->won;
    for (auto& v:vouchers) if (v.purse==from) v.purse=into;
    if (player==from) player=into;
    remove(from);
}

void Purses::detach(const std::string& key) {
    if (auto* p=find(key)) p->keys.erase(std::find(p->keys.begin(),p->keys.end(),key));
}

bool Purses::blank(const Purse& p) const {
    return !p.balance && !p.pending && !p.games && p.keys.size()<2 && p.id!=player &&
        std::none_of(vouchers.begin(),vouchers.end(),[&](const Voucher& v) { return v.purse==p.id; });
}

void Purses::write(std::ostream& out) const {
    out<<"purses\t"<<personal<<'\t'<<player<<'\n';
    // Earlier versions know one browser for each purse. They skip the other lines.
    auto first=[](const Purse& p) { return p.keys.empty() ? std::string{} : store::encode(p.keys[0]); };
    for (const auto& p:all) {
        out<<"purse\t"<<p.id<<'\t'<<first(p)<<'\t'<<store::encode(p.name)<<'\t'<<p.balance<<'\t'
           <<p.games<<'\t'<<p.played<<'\t'<<p.won<<'\t'<<p.pending<<'\n';
        for (size_t i=1; i<p.keys.size(); ++i) out<<"link\t"<<p.id<<'\t'<<store::encode(p.keys[i])<<'\n';
    }
    for (const auto& key:apart) out<<"apart\t"<<store::encode(key)<<'\n';
    if (serial>=0) out<<"serial\t"<<serial<<'\n';
    for (const auto& v:vouchers) if (const auto* p=find(v.purse))
        out<<"voucher\t"<<v.open<<'\t'<<(p->keys.empty() ? std::to_string(p->id) : first(*p))<<'\t'<<v.code<<'\t'<<v.amount<<'\t'<<store::encode(v.date)<<'\n';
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
            const auto* owner=find(store::decode(f[2]));
            v.purse=owner ? owner->id : int(std::clamp(store::number(f[2]),0LL,1000000000LL));
            v.code=f[3];
            v.amount=int(std::clamp(store::number(f[4]),0LL,(long long)(limit)));
            v.date=store::decode(f[5]);
            if (find(v.purse) && !v.code.empty() && v.amount) vouchers.push_back(std::move(v));
        } else if (f[0]=="link" && f.size()>=3) {
            auto key=store::decode(f[2]);
            auto* p=find(int(std::clamp(store::number(f[1]),0LL,1000000000LL)));
            if (p && !key.empty() && !find(key)) p->keys.push_back(std::move(key));
        } else if (f[0]=="apart" && f.size()>=2) {
            if (auto key=store::decode(f[1]); !key.empty()) apart.insert(std::move(key));
        } else if (f[0]=="purse" && f.size()>=8) {
            Purse p;
            p.id=int(std::clamp(store::number(f[1]),0LL,1000000000LL));
            auto key=store::decode(f[2]);
            p.name=store::decode(f[3]);
            p.balance=int(std::clamp(store::number(f[4]),0LL,(long long)(limit)));
            p.games=std::clamp(store::number(f[5]),0LL,most);
            p.played=std::clamp(store::number(f[6]),0LL,most);
            p.won=std::clamp(store::number(f[7]),0LL,most);
            if (f.size()>=9) {
                // The power went out while the ball rolled.
                auto prize=std::min(std::clamp(store::number(f[8]),0LL,(long long)(limit)),(long long)(limit)-p.balance);
                p.balance+=int(prize);
                p.won+=prize;
            }
            if (!p.id || !visibleLength(p.name,nameLimit) || find(p.id) || find(key)) continue;
            if (!key.empty()) p.keys={std::move(key)};
            all.push_back(std::move(p));
        }
    }
    if (!find(player)) player=0;
}
