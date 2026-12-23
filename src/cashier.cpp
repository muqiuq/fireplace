#include "cashier.hpp"
#include "digest.hpp"
#include "process.hpp"
#include "store.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <vector>

namespace fs=std::filesystem;

Cashier::Cashier(const fs::path& home,fs::path tool) : curl(std::move(tool)) {
    if (!home.empty()) file=home/"cashier";
}

bool Cashier::validUrl(const std::string& url) {
    size_t scheme=url.rfind("https://",0)==0 ? 8 : url.rfind("http://",0)==0 ? 7 : 0;
    if (!scheme || url.size()<=scheme || url.size()>500 || std::string("/?:@").find(url[scheme])!=std::string::npos) return false;
    return std::all_of(url.begin(),url.end(),[](unsigned char c) { return c>32 && c<127 && c!='"' && c!='\\' && c!='#' && c!='<' && c!='>'; });
}

bool Cashier::validKey(const std::string& key) {
    return key.size()>=16 && key.size()<=128 && std::all_of(key.begin(),key.end(),[](unsigned char c) { return c>32 && c<127; });
}

Cashier::Settings Cashier::settings() const {
    std::lock_guard<std::mutex> guard(lock);
    Settings s;
    std::ifstream input(file);
    std::string head,row;
    if (file.empty() || !std::getline(input,head) || head!="fireplace-cashier\t1" || !std::getline(input,row)) return s;
    auto f=store::split(row,'\t');
    if (f.size()<3) return s;
    s.post=f[0]!="GET";
    s.url=store::decode(f[1]);
    s.key=store::decode(f[2]);
    return validUrl(s.url) && validKey(s.key) ? s : Settings{};
}

int Cashier::save(Settings next) {
    if (next.key.empty()) next.key=settings().key;
    if (file.empty()) return 503;
    if (!validUrl(next.url)) return 400;
    if (!validKey(next.key)) return 422;
    std::lock_guard<std::mutex> guard(lock);
    // store::write creates private files.
    return store::write(file,"fireplace-cashier\t1\n"+std::string(next.post ? "POST" : "GET")+'\t'+store::encode(next.url)+'\t'+store::encode(next.key)+'\n') ? 204 : 500;
}

bool Cashier::forget() {
    std::lock_guard<std::mutex> guard(lock);
    return file.empty() || unlink(file.c_str())==0 || errno==ENOENT;
}

std::string Cashier::code(int amount,int serial,const std::string& key) {
    char digits[32];
    std::snprintf(digits,sizeof digits,"%07d%04d",amount,serial);
    // 48 bits are exact in every language, also where all numbers are doubles.
    auto sign=std::stoull(hmacSha256(key,digits).substr(0,12),nullptr,16)%1000000000ULL;
    char all[48];
    std::snprintf(all,sizeof all,"%s%09llu",digits,sign);
    std::string out;
    for (int i=0; i<20; ++i) {
        if (i && i%4==0) out+='-';
        out+=all[i];
    }
    return out;
}

namespace {
bool ok(const std::string& text) {
    return text.size()==2 && std::toupper(static_cast<unsigned char>(text[0]))=='O' && std::toupper(static_cast<unsigned char>(text[1]))=='K';
}
}

bool Cashier::agrees(const std::string& body) {
    constexpr const char* blank=" \t\r\n";
    auto from=body.rfind("\xEF\xBB\xBF",0)==0 ? size_t(3) : size_t(0);
    from=body.find_first_not_of(blank,from);
    if (from==std::string::npos) return false;
    auto text=body.substr(from,body.find_last_not_of(blank)-from+1);
    if (ok(text) || ok(text.size()==4 && text.front()=='"' && text.back()=='"' ? text.substr(1,2) : "")) return true;
    if (text.front()!='{') return false;
    // Only a "status" of the outer object counts, so skip everything that is nested.
    std::vector<char> open;
    std::string key;
    bool value=false, found=false;
    for (size_t i=0; i<text.size(); ++i) {
        char c=text[i];
        if (std::isspace(static_cast<unsigned char>(c))) continue;
        if (c=='"') {
            std::string word;
            for (++i; i<text.size() && text[i]!='"'; ++i) {
                if (text[i]=='\\') word+=text[i++];
                if (i<text.size()) word+=text[i];
            }
            if (i>=text.size()) return false;
            if (open.size()!=1) continue;
            if (value) {
                if (key=="status") {
                    if (!ok(word)) return false;
                    found=true;
                }
            } else key=word;
        } else if (c=='{' || c=='[') {
            if (open.size()==1 && key=="status") return false;
            open.push_back(c);
        } else if (c=='}' || c==']') {
            if (open.empty() || (open.back()=='{')!=(c=='}')) return false;
            open.pop_back();
            if (open.empty()) return found && i+1==text.size();
        } else if (open.size()==1) {
            if (c==':') value=true;
            else if (c==',') { value=false; key.clear(); }
            else if (key=="status") return false;    // A number or a word is not "OK"
        }
    }
    return false;
}

std::string Cashier::date() {
    auto now=std::time(nullptr);
    std::tm local{};
    localtime_r(&now,&local);
    char text[40];
    std::string out(text,std::strftime(text,sizeof text,"%Y-%m-%dT%H:%M:%S%z",&local));
    if (out.size()==24) out.insert(22,":");
    return out;
}

Cashier::Answer Cashier::send(const Settings& to,const std::string& code,int amount,const std::string& date) const {
    std::string when;
    for (char c:date) when+=c=='+' ? "%2B" : c==':' ? "%3A" : std::string(1,c);
    auto fields="code="+code+"&amount="+std::to_string(amount)+"&date="+when;
    // The code and the URL stay out of the process list: curl reads them from a private file.
    std::error_code error;
    auto path=(fs::temp_directory_path(error)/"fireplace-cash-XXXXXX").string();
    int fd=error ? -1 : mkstemp(path.data());
    if (fd<0) return Answer::Unreachable;
    auto config="url = \""+to.url+(to.post ? "" : (to.url.find('?')==std::string::npos ? "?" : "&")+fields)+"\"\n"+
                (to.post ? "data = \""+fields+"\"\n" : "");
    bool written=::write(fd,config.data(),config.size())==ssize_t(config.size());
    written=close(fd)==0 && written;
    ProcessResult result;
    std::string body,last;
    size_t received=0;
    if (written) {
        ProcessOptions run;
        run.argv={curl.string(),"--disable","--silent","--globoff","--proto","=http,https","--connect-timeout","5","--max-time","10",
                  "--user-agent","Fireplace","--config",path,"--write-out","\\nfireplace-answer:%{http_code} %{time_pretransfer}\\n"};
        run.environment={"PATH=/usr/bin:/bin"};
        run.timeout=std::chrono::seconds(12);
        run.niceness=0;
        result=runProcess(run,[&](const std::string& line) {
            received+=line.size()+1;
            if (line.rfind("fireplace-answer:",0)==0) last=line.substr(17);
            else if (received<=65536) body+=line+'\n';
        },[&]{ return stopping || received>65536; });
    }
    unlink(path.c_str());
    if (!written || !result.started) return Answer::Unreachable;
    if (!result.succeeded()) {
        // Without a finished connection, nobody has seen the code.
        auto space=last.find(' ');
        bool connected=space==std::string::npos || last.find_first_not_of("0.,",space+1)!=std::string::npos;
        bool before=result.status==126 || result.status==127 || (result.status>=1 && result.status<=7) || result.status==35 || result.status==60;
        return before || !connected ? Answer::Unreachable : Answer::Unknown;
    }
    auto status=last.substr(0,3);
    if (status=="200") return agrees(body) ? Answer::Paid : Answer::Refused;
    // A server that has failed may have seen the code before.
    return status.empty() || status[0]=='5' || status=="000" ? Answer::Unknown : Answer::Refused;
}
