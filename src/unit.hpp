#pragma once

#include <string>

// How amounts are written. Fireplace counts in credits, "C". In the controller mode, the game
// master says what 100 of them cost, in hundredths of its own unit.
struct Unit {
    int price=0;                                    // 0 means plain credits
    std::string symbol;
    bool before=false;                              // "$ 5" instead of "5 $"

    static std::string grouped(long long number) {  // 1’234’567
        auto whole=std::to_string(number);
        for (int i=int(whole.size())-3; i>0; i-=3) whole.insert(size_t(i),"’");
        return whole;
    }
    // Rounded down to hundredths, as the game master books it.
    long long cents(long long credits) const { return credits*price/100; }
    static std::string decimals(long long cents) {
        int rest=int(cents%100);
        return !rest ? std::string{} : rest<10 ? ".0"+std::to_string(rest) : "."+std::to_string(rest);
    }
    std::string dress(const std::string& number) const {
        if (!price) return number+" C";
        return symbol.empty() ? number : before ? symbol+" "+number : number+" "+symbol;
    }
    std::string sum(long long cents) const { return dress(grouped(cents/100)+decimals(cents)); }
    // Without the unit, where there is only room for a number
    std::string number(long long credits) const {
        return price ? grouped(cents(credits)/100)+decimals(cents(credits)) : grouped(credits);
    }
    std::string money(long long credits) const { return dress(number(credits)); }
    // As short as it has to be on a chip
    std::string chip(long long credits) const {
        long long hundredths=price ? cents(credits) : credits*100, whole=hundredths/100;
        if (whole<1000) return std::to_string(whole)+decimals(hundredths);
        return std::to_string(whole/1000)+(whole%1000/100 ? "."+std::to_string(whole%1000/100) : "")+"k";
    }
};
