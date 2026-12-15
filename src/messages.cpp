#include "messages.hpp"

#include <algorithm>
#include <cmath>

MessageSchedule::MessageSchedule(int duration,int percent,Effect effect,int characters)
    : seconds(duration), frequency(percent) {
    if (frequency==100) return;
    // Aim for eight-second appearances, allowing more time to reveal a
    // whole sequence in the flames. Avoid rapid blinking at high percentages.
    double target=effect==Effect::Flames ? std::max(8.0,1.25*characters) : 8.0;
    double visible=seconds*frequency/100.0;
    int maxGaps=int((seconds-visible)/2);
    appearances=std::max(1,std::min(int(std::round(visible/target)),maxGaps));
}

MessageSchedule::Window MessageSchedule::at(double elapsed) const {
    if (elapsed<0 || elapsed>=seconds) return {};
    // Derive every boundary from the start time to avoid accumulating drift.
    double cycles=elapsed*appearances/seconds;
    double phase=cycles-std::floor(cycles);
    double fraction=frequency/100.0;
    if (phase>=fraction) return {};
    double period=double(seconds)/appearances;
    return {float(period*phase),float(period*(fraction-phase))};
}

Message::Message(int id,int owner,std::string text,Effect effect,int characters,int seconds,int frequency)
    : id(id),owner(owner),text(std::move(text)),effect(effect),
      schedule(seconds,frequency,effect,characters) {
    double visible=seconds*frequency/(100.0*schedule.appearances);
    double target=effect==Effect::Flames ? 1.25*characters : 8.0;
    turnsPerAppearance=std::max(1,int(std::round(visible/target)));
}

// Compute boundaries from the start, never from the previous frame.
double Message::boundary() const {
    double period=double(schedule.seconds)/schedule.appearances;
    if (gap) return period*(turn/turnsPerAppearance);
    double fraction=double(turn%turnsPerAppearance+1)/turnsPerAppearance;
    return period*(turn/turnsPerAppearance+fraction*schedule.frequency/100.0);
}

const char* Message::status() const {
    return paused ? "paused" : gap ? "resting" : playing ? "showing" : "queued";
}

Message* Messages::find(int id) {
    for (auto& item:items) if (item.id==id) return &item;
    return nullptr;
}

void Messages::put(Message message) {
    message.ticket=nextTicket++;
    if (auto old=find(message.id)) {
        message.paused=old->paused;
        *old=std::move(message);
    } else items.push_back(std::move(message));
    advance(0);
}

void Messages::remove(int id) {
    items.erase(std::remove_if(items.begin(),items.end(),
        [id](const auto& m){return m.id==id;}),items.end());
    advance(0);
}

void Messages::pause(Message& message,bool paused) {
    if (message.paused==paused) return;
    message.paused=paused;
    message.shownSince=message.elapsed;
    message.playing=false;
    message.ticket=nextTicket++;
    advance(0);
}

void Messages::advance(double seconds) {
    if (items.empty()) return;
    for (auto effect : {Effect::Flames,Effect::Embers,Effect::Smoke}) run(effect,seconds);
    items.erase(std::remove_if(items.begin(),items.end(),
        [](const auto& m){return m.elapsed>=m.schedule.seconds;}),items.end());
}

void Messages::run(Effect effect,double seconds) {
    // Advance directly to the next handoff or end of a gap, even if the
    // window was minimized or a frame was delayed.
    for (;;) {
        Message* current=nullptr;
        double step=seconds;
        for (auto& m:items) {
            if (m.effect!=effect || m.paused || m.elapsed>=m.schedule.seconds) continue;
            if (m.gap) step=std::min(step,m.boundary()-m.elapsed);
            else if (!current || m.playing || (!current->playing && m.ticket<current->ticket))
                current=&m;
        }
        if (current) {
            // A waiting caption fades back in at its next turn.
            if (!current->playing) {
                for (auto& other:items)
                    if (&other!=current && other.effect==effect && !other.gap)
                        other.shownSince=other.elapsed;
            }
            current->playing=true;
            step=std::min(step,current->boundary()-current->elapsed);
        }
        if (seconds<=0) return;
        seconds-=step;
        for (auto& m:items) {
            if (m.effect!=effect || m.paused || (!m.playing && !m.gap)) continue;
            m.elapsed+=step;
            double end=m.boundary();
            if (m.elapsed+1e-8<end) continue;
            m.elapsed=std::min(end,double(m.schedule.seconds));
            if (m.schedule.seconds-m.elapsed<1e-8) m.elapsed=m.schedule.seconds;
            if (m.gap) {
                m.gap=false;
                m.shownSince=m.elapsed;
                m.ticket=nextTicket++;
            } else {
                ++m.turn;
                m.gap=m.schedule.frequency<100 && m.turn%m.turnsPerAppearance==0;
                m.playing=false;
                m.ticket=nextTicket++;
            }
        }
    }
}

Caption Messages::caption(Effect effect) const {
    const Message* current=nullptr;
    bool competing=false;
    for (const auto& m:items) {
        if (m.effect!=effect || m.paused || m.gap) continue;
        if (m.playing) current=&m;
        else competing=true;
    }
    if (!current) return {};
    const auto& m=*current;
    auto window=m.schedule.at(m.elapsed);
    // Flames always finish a full sequence before handing off. A lone
    // smoke or ember caption remains steady across consecutive turns.
    if (effect==Effect::Flames) {
        double span=m.schedule.seconds*m.schedule.frequency/
                    (100.0*m.schedule.appearances*m.turnsPerAppearance);
        double left=m.boundary()-m.elapsed;
        return {m.text,float(std::max(0.0,span-left)),float(left)};
    }
    if (competing) window.remaining=float(m.boundary()-m.elapsed);
    return {m.text,float(m.elapsed-m.shownSince),window.remaining};
}
