#pragma once

#include <iterator>

// The triumph after the golden egg: from the Earth to the end of the universe while a song
// plays. Everything happens when the song says so, so each song has its own times.
namespace triumph {
// The golden egg lies in the nest for a moment before the song starts.
constexpr double revealSeconds=2.6;
constexpr double silentSeconds=20;                  // Without a song

enum class Act { Reveal, Earth, Space, Emperor, King, Queen, Champion, Eternal, Finale };

struct Line { double at; const char* words; };
struct Score {
    // When each act begins, in seconds of the song. A champion of -1 is not in the song.
    double space, supreme, galactic, emperor, crowned, king, queen, champion, eternal, finale;
    Line verse[4];                                  // During the first two acts
    const char* eternally;                          // What belongs to the word ETERNAL
};
// In the order of assets/eternal-1.mp3 to eternal-4.mp3, and then for silence
constexpr Score scores[]={
    {3.9, 5.9, 6.16, 6.78, 7.44, 8.34, 9.26,10.12,12.36,15.0, {{1.6,"ONE GOLDEN EGG"},{4.1,"THE COSMOS CALLS"},{99,""},{99,""}},"RULER OF THE MULTIVERSE"},
    {5.1, 8.2, 8.52, 8.88, 9.4, 10.28,11.04,11.96,14.9,17.6, {{1.7,"THE GOLDEN EGG IN HAND"},{3.5,"THE GALAXIES IGNITE"},{5.1,"FEATHERS RAISED"},{6.3,"CLAIM THE CROWN TONIGHT"}},"THRONE ACROSS THE MULTIVERSE"},
    {5.0, 8.2, 8.45, 8.8, 9.64, 11.1, 11.84,-1,   12.92,15.2, {{.86,"CLAIM THE GOLDEN EGG"},{3.3,"THE VOID BOWS LOW"},{4.7,"ACROSS EVERY WORLD"},{6.2,"YOUR BANNERS GROW"}},"IS YOUR NAME"},
    {6.2,10.16,10.6, 11.12,12.36,14.54,15.52,-1,   16.38,17.9, {{.98,"CLAIM THE GOLDEN EGG"},{3.98,"THE VOID BOWS LOW"},{5.94,"ACROSS EVERY WORLD"},{8,"YOUR BANNERS GROW"}},"IS YOUR NAME"},
    {5.0, 8.0, 8.4,  8.8, 9.6, 11.0, 12.0, 13.0,  14.4,17.0, {{1,"CLAIM THE GOLDEN EGG"},{3.3,"THE VOID BOWS LOW"},{5,"ACROSS EVERY WORLD"},{6.6,"YOUR BANNERS GROW"}},"IS YOUR NAME"}};
constexpr int silent=int(std::size(scores))-1;

inline const Score& score(int song) { return scores[song<0 || song>silent ? silent : song]; }

inline Act actAt(const Score& s,double t) {
    if (t<0) return Act::Reveal;
    if (t<s.space) return Act::Earth;
    if (t<s.supreme) return Act::Space;
    if (t<s.king) return Act::Emperor;
    if (t<s.queen) return Act::King;
    if (t<(s.champion<0 ? s.eternal : s.champion)) return Act::Queen;
    if (t<s.eternal) return Act::Champion;
    return t<s.finale ? Act::Eternal : Act::Finale;
}
// The line of the verse at this moment, or null.
inline const Line* lineAt(const Score& s,double t) {
    const Line* found=nullptr;
    for (const auto& line:s.verse) if (t>=line.at) found=&line;
    return t<s.supreme ? found : nullptr;
}
}
