#pragma once

#include <array>
#include <string>

// The rules of roulette with a zero and a double zero. Every pocket is equally likely.
namespace roulette {
constexpr int pockets=38, doubleZero=37;            // Pocket 37 is the double zero
// As they lie on the wheel, clockwise
constexpr std::array<int,pockets> wheel{0,28,9,26,30,11,7,20,32,17,5,22,34,15,3,24,36,13,1,
                                        doubleZero,27,10,25,29,12,8,19,31,18,6,21,33,16,4,23,35,14,2};
// What a chip can lie on: the 38 numbers, then these.
enum Spot { Red=pockets, Black, Odd, Even, Low, High, Dozen1, Dozen2, Dozen3, Column1, Column2, Column3, spots };
using Bets=std::array<int,spots>;

constexpr bool red(int n) {
    if (n<1 || n>36) return false;
    // Red is odd in the first ten and from 19 to 28, and even in between.
    bool odd=n%2;
    return n<=10 || (n>=19 && n<=28) ? odd : !odd;
}
constexpr bool wins(int spot,int pocket) {
    if (spot<pockets) return spot==pocket;
    if (pocket<1 || pocket>36) return false;        // The house keeps everything else
    switch (spot) {
    case Red: return red(pocket);
    case Black: return !red(pocket);
    case Odd: return pocket%2;
    case Even: return !(pocket%2);
    case Low: return pocket<=18;
    case High: return pocket>18;
    case Dozen1: case Dozen2: case Dozen3: return (pocket-1)/12==spot-Dozen1;
    default: return (pocket-1)%3==spot-Column1;
    }
}
// What a winning chip brings back, with the chip itself
constexpr int returns(int spot) { return spot<pockets ? 36 : spot>=Dozen1 ? 3 : 2; }
inline int payout(const Bets& bets,int pocket) {
    int sum=0;
    for (int i=0; i<spots; ++i) if (bets[size_t(i)] && wins(i,pocket)) sum+=bets[size_t(i)]*returns(i);
    return sum;
}
inline int total(const Bets& bets) {
    int sum=0;
    for (int amount:bets) sum+=amount;
    return sum;
}
inline std::string name(int spot) {
    constexpr const char* names[]={"red","black","odd","even","low","high","dozen1","dozen2","dozen3","column1","column2","column3"};
    return spot==doubleZero ? "00" : spot<pockets ? std::to_string(spot) : names[spot-pockets];
}
// The spot of a name, or -1.
inline int find(const std::string& text) {
    for (int i=0; i<spots; ++i) if (name(i)==text) return i;
    return -1;
}
constexpr int place(int pocket) {
    int i=0;
    while (wheel[size_t(i)]!=pocket) ++i;
    return i;
}
}
