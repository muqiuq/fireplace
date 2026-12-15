#include "screen.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unistd.h>

using namespace std::chrono_literals;

int ScreenSchedule::parse(const std::string& time) {
    if (time.size()!=5 || time[2]!=':') return -1;
    for (int i:{0,1,3,4}) if (time[i]<'0' || time[i]>'9') return -1;
    int h=10*(time[0]-'0')+time[1]-'0', m=10*(time[3]-'0')+time[4]-'0';
    return h<24 && m<60 ? h*60+m : -1;
}

std::string ScreenSchedule::format(int minute) {
    char text[24];
    std::snprintf(text,sizeof text,"%02d:%02d",minute/60,minute%60);
    return text;
}

namespace {
int localMinute() {
    auto now=std::time(nullptr);
    std::tm local{};
    localtime_r(&now,&local);
    return local.tm_hour*60+local.tm_min;
}

bool valid(ScreenSchedule s) {
    return s.on>=0 && s.on<1440 && s.off>=0 && s.off<1440 && s.on!=s.off;
}

bool save(const std::filesystem::path& path,ScreenSchedule s) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(),error);
    if (error) return false;
    auto tmp=path.string()+".XXXXXX";
    int fd=mkstemp(tmp.data());
    if (fd<0) return false;
    auto line=std::to_string(s.enabled)+" "+std::to_string(s.on)+" "+std::to_string(s.off)+"\n";
    bool ok=write(fd,line.data(),line.size())==ssize_t(line.size());
    if (close(fd)==0 && ok && rename(tmp.c_str(),path.c_str())==0) return true;
    unlink(tmp.c_str());
    return false;
}
} // namespace

struct ScreenPower::Impl {
    using Time=std::chrono::steady_clock;
    std::filesystem::path path;
    Device device;
    Clock minute;
    std::mutex mutex;
    std::condition_variable changed;
    ScreenSchedule schedule;
    std::optional<bool> actual, request;
    std::optional<bool> unconfirmed;
    bool scheduledOn=false, applying=false, quit=false;
    unsigned retries=0;
    Time::time_point pinUntil{};
    std::thread worker;

    Impl(std::filesystem::path file,Device output,Clock clock)
        : path(std::move(file)), device(std::move(output)), minute(clock ? clock : localMinute) {
        std::ifstream input(path);
        ScreenSchedule s;
        if (input>>s.enabled>>s.on>>s.off && valid(s)) schedule=s;
        scheduledOn=schedule.activeAt(minute());
        if (schedule.enabled) set(scheduledOn,true);
        worker=std::thread([this]{ run(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> guard(mutex);
            quit=true;
            changed.notify_one();
        }
        worker.join();
    }

    void set(bool on,bool automatic=false) {
        pinUntil={};
        request=on;
        unconfirmed.reset();
        retries=automatic ? 3 : 0;
        changed.notify_one();
    }

    // A compositor may stop delivering frames to SDL while the monitor
    // sleeps. Both the clock and the wake request must run independently.
    void run() {
        std::unique_lock<std::mutex> guard(mutex);
        Time::time_point poll{};
        while (!quit) {
            auto now=Time::now();
            bool active=schedule.activeAt(minute());
            if (schedule.enabled && active!=scheduledOn) {
                scheduledOn=active;
                set(active,true);
            }
            if (pinUntil!=Time::time_point{} && now>=pinUntil) set(false);
            if (request || now>=poll) {
                // Retry scheduled changes when a display is still starting up.
                auto target=request;
                request.reset();
                if (!target && unconfirmed && retries) {
                    target=unconfirmed;
                    --retries;
                }
                applying=target.has_value();
                guard.unlock();
                auto result=device(target);
                guard.lock();
                actual=result;
                applying=false;
                if (!request) {
                    if (target) unconfirmed=target;
                    if (result==unconfirmed) unconfirmed.reset();
                }
                poll=Time::now()+(unconfirmed || actual==false ? 3s : 10s);
                continue;
            }
            changed.wait_for(guard,1s);
        }
    }
};

ScreenPower::ScreenPower(std::filesystem::path file,Device device,Clock clock)
    : impl(new Impl(std::move(file),std::move(device),std::move(clock))) {}
ScreenPower::~ScreenPower()=default;

void ScreenPower::power(bool on) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->set(on);
}

bool ScreenPower::configure(ScreenSchedule s) {
    if (!valid(s) || !save(impl->path,s)) return false;
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->schedule=s;
    impl->scheduledOn=s.activeAt(impl->minute());
    if (s.enabled) impl->set(impl->scheduledOn,true);
    else impl->retries=0;
    return true;
}

void ScreenPower::pairing(bool visible) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    if (visible && impl->actual==false && !impl->request && !impl->applying) {
        impl->set(true);
        impl->pinUntil=Impl::Time::now()+60s;
    } else if (!visible && impl->pinUntil!=Impl::Time::time_point{}) impl->set(false);
}

bool ScreenPower::asleep() const {
    std::lock_guard<std::mutex> guard(impl->mutex);
    return impl->actual==false;
}

std::string ScreenPower::status() {
    std::lock_guard<std::mutex> guard(impl->mutex);
    const auto& s=impl->schedule;
    std::ostringstream out;
    out<<"{\"power\":"<<(impl->actual ? (*impl->actual ? "1":"0") : "null")
       <<",\"pending\":"<<(impl->applying || impl->request.has_value())
       <<",\"failed\":"<<impl->unconfirmed.has_value()<<",\"enabled\":"<<s.enabled
       <<",\"on\":\""<<ScreenSchedule::format(s.on)<<"\",\"off\":\""<<ScreenSchedule::format(s.off)
       <<"\",\"now\":\""<<ScreenSchedule::format(impl->minute())<<"\"}";
    return out.str();
}
