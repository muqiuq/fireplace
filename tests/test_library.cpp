#include "digest.hpp"
#include "id3.hpp"
#include "library.hpp"
#include "music.hpp"
#include "text.hpp"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <array>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace fs=std::filesystem;

namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
}

std::string syncsafe(size_t n) {
    return {char(n>>21&127),char(n>>14&127),char(n>>7&127),char(n&127)};
}
std::string be32(size_t n) {
    return {char(n>>24&255),char(n>>16&255),char(n>>8&255),char(n&255)};
}
std::string frame3(const std::string& id,const std::string& data) { return id+be32(data.size())+std::string(2,'\0')+data; }
std::string frame4(const std::string& id,const std::string& data,int flags=0) {
    return id+syncsafe(data.size())+char(flags>>8)+char(flags&255)+data;
}
std::string tag(int major,const std::string& frames,int flags=0) {
    return std::string("ID3")+char(major)+'\0'+char(flags)+syncsafe(frames.size())+frames;
}
std::string read(const fs::path& path) {
    std::ifstream input(path,std::ios::binary);
    return {std::istreambuf_iterator<char>{input},{}};
}
void write(const fs::path& path,const std::string& data) {
    std::ofstream(path,std::ios::binary)<<data;
}

void checkText() {
    check(cleanText("a\x1b[31mred\x1b[0m\x01\tb")=="ared\tb","strip escapes and controls");
    check(cleanText("x\xffy")=="x\xEF\xBF\xBDy" && cleanText("\xc0\xaf")=="\xEF\xBF\xBD\xEF\xBF\xBD","replace invalid UTF-8");
    check(cleanText("\xed\xa0\x80")=="\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD","reject surrogates");
    check(cleanText("a\nb")=="ab" && cleanText("a\nb",true)=="a\nb","newlines on request");
    check(cleanText("caf\xc3\xa9 \xe2\x98\x95 \xf0\x9f\x94\xa5")=="caf\xc3\xa9 \xe2\x98\x95 \xf0\x9f\x94\xa5","keep valid text");
    check(jsonString("a\"b\\c\nd\x02")=="\"a\\\"b\\\\c\\u000ad\"","JSON escapes");
    check(truncateUtf8("\xc3\xa9\xc3\xa9",3)=="\xc3\xa9","truncate on a character boundary");
    check(sha256("abc")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA-256");
    check(sha256(std::string(1000000,'a'))=="cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0","long SHA-256");
}

void checkTags() {
    // ID3v2.3 with UTF-16 and Latin-1 text plus a compressed frame to skip.
    auto utf16=std::string("\x01\xff\xfe",3)+std::string("C\0a\0f\0\xe9\0 \0\x15\x26",12);
    auto v23=tag(3,frame3("TCOM",std::string("\0x",2))+frame3("TIT2",utf16)+
                    frame3("TPE1",std::string("\0Bj\xf6rk",6))+frame3("TALB",std::string("\x03Live\0",6)));
    auto tags=parseTags(v23,"");
    check(tags.title=="Caf\xc3\xa9 \xe2\x98\x95" && tags.artist=="Bj\xc3\xb6rk" && tags.album=="Live","ID3v2.3 text");
    // ID3v2.4 with syncsafe sizes, a data length indicator and unsynchronisation.
    // Latin-1 "ÿà" is FF E0, which unsynchronisation stores as FF 00 E0.
    auto unsynced=std::string("\x00\xff\x00\xe0",4);
    auto v24=tag(4,frame4("TIT2",be32(4)+unsynced,0x0003)+frame4("TPE1",std::string("\x02\x00X",3)));
    tags=parseTags(v24,"");
    check(tags.title=="\xc3\xbf\xc3\xa0","ID3v2.4 unsynchronised frame");
    check(tags.artist=="X","ID3v2.4 UTF-16BE");
    auto v22=tag(2,std::string("TT2")+char(0)+char(0)+char(4)+std::string("\0Old",4));
    check(parseTags(v22,"").title=="Old","ID3v2.2");
    std::string v1="TAG"+std::string("Title\0",6)+std::string(24,'\0')+"Artist"+std::string(24,' ')+std::string(65,'\0');
    tags=parseTags("",v1);
    check(v1.size()==128 && tags.title=="Title" && tags.artist=="Artist" && tags.album.empty() && !tags.number,"ID3v1");
    v1[125]=0;
    v1[126]=7;
    check(parseTags("",v1).number==7,"ID3v1.1 track number");
    check(parseTags(tag(3,frame3("TRCK",std::string(1,'\0')+"3/12")),"").number==3 &&
          parseTags(tag(4,frame4("TRCK",std::string("\3")+"11")),"").number==11 &&
          parseTags(tag(3,frame3("TRCK",std::string(1,'\0')+"x")),"").number==0,"track numbers");
    tags=parseTags(tag(3,frame3("TIT2","\x03"+std::string(300,'a')+"\n\x1b[1m")),"");
    check(tags.title==std::string(200,'a'),"limit and clean fields");
    auto broken=tag(3,frame3("TIT2","\x03" "Fine")+"TPE1"+be32(9999));
    check(parseTags(broken,"").title=="Fine" && parseTags(broken.substr(0,14),"").title.empty(),"truncated tags");
    check(parseTags(std::string("ID3\xff",4)+std::string(6,'\xff'),"").title.empty(),"unknown version");
}

void checkLibrary(const fs::path& dir) {
    auto tone=read("tests/tone.mp3");
    check(tone.size()>45,"tone fixture");
    auto audio=tone.substr(45); // Without the fixture's own encoder tag
    auto tagged=[&](const std::string& title,const std::string& artist) {
        return tag(3,frame3("TIT2","\x03"+title)+frame3("TPE1","\x03"+artist))+audio;
    };
    auto music=dir/"music", home=dir/"home";
    fs::create_directories(music);
    write(music/"b.mp3",tagged("Zebra","Herd"));
    write(music/"a.mp3",tone);
    write(music/".hidden.mp3",tone);
    write(music/"notes.txt","x");
    fs::create_symlink(music/"a.mp3",music/"link.mp3");
    int a, b, c;
    std::string playlist;
    {
        Library library(music,home);
        auto order=library.order("library");
        check(order && order->size()==2,"scan MP3 files only");
        a=(*order)[0];
        b=(*order)[1];
        check(library.track(a)->title=="a" && library.track(b)->title=="Zebra" && library.track(b)->artist=="Herd",
              "titles from tags or filenames");
        library.waitForDurations();
        check(library.track(a)->duration==0 && library.json().find("\"duration\":-1")==std::string::npos,"durations");
        check(library.edit(a,"  Aurora ","Band","")==204 && library.track(a)->title=="Aurora","edit details");
        check(library.edit(a,"","x","")==400 && library.edit(a,"x",std::string(201,'y'),"")==400 &&
              library.edit(99,"x","","")==404,"edit validation");
        check(*library.order("library")==std::vector<int>({a,b}),"title order");
        unsigned before=library.revision();
        int status=library.upload("c.mp3",tone.size(),[&](const Library::Sink& sink){
            return sink(tone.data(),tone.size());
        });
        check(status==204 && library.revision()!=before,"upload");
        c=library.findFile("c.mp3");
        check(c>b && library.upload("c.mp3",tone.size(),[&](const Library::Sink& sink){
            return sink(tone.data(),tone.size());
        })==409,"no replacement");
        check(library.upload("d.mp3",3,[&](const Library::Sink& sink){ return sink("bad",3); })==415 &&
              !fs::exists(music/"d.mp3"),"reject damaged upload");
        write(dir/"download.mp3",tagged("A/B: \"Live\"","Artist"));
        auto [first,imported]=library.import(dir/"download.mp3","fallback",{"youtube abc","https://example.com/v"});
        auto [second,again]=library.import(dir/"download.mp3","fallback",{"youtube def",""});
        check(first==204 && second==204 && library.track(imported)->file=="A-B- \"Live\".mp3" &&
              library.track(again)->file=="A-B- \"Live\" (2).mp3","import names");
        auto keys=library.sources();
        check(library.track(imported)->url=="https://example.com/v" && keys.size()==2 &&
              std::count(keys.begin(),keys.end(),"youtube abc"),"download origin");
        write(dir/"plain.mp3",tone);
        auto [plain,untitled]=library.import(dir/"plain.mp3",".hidden/\x01",{});
        check(plain==204 && library.track(untitled)->file=="hidden-.mp3","fallback import name");
        check(library.import(dir/"notes.txt","x",{}).first==415 || library.import(dir/"missing.mp3","x",{}).first==415,
              "import needs MP3");
        auto [created,id]=library.createPlaylist(" Evening ");
        playlist=std::to_string(id);
        check(created==200 && library.createPlaylist("").first==400 &&
              library.createPlaylist(std::string(61,'x')).first==400,"create playlist");
        check(library.addToPlaylist(id,{b,a,b})==204 && library.addToPlaylist(id,{99})==400 &&
              library.addToPlaylist(99,{a})==404 && library.addToPlaylist(id,{})==400,"add entries");
        check(library.moveInPlaylist(id,2,0)==204 && library.removeFromPlaylist(id,2)==204 &&
              library.moveInPlaylist(id,0,5)==400 && library.removeFromPlaylist(id,9)==400,"reorder");
        check(*library.order(playlist)==std::vector<int>({b,b}),"playlist order");
        check(library.addToPlaylist(id,std::vector<int>(998,c))==204 && library.addToPlaylist(id,{c})==409,"entry limit");
        check(library.removeFromPlaylist(id,1999)==400 && library.renamePlaylist(id,"Late")==204,"rename");
        for (size_t n=1; n<Library::playlistLimit; ++n) check(library.createPlaylist("p").first==200,"more playlists");
        check(library.createPlaylist("p").first==409,"playlist limit");
        check(library.json().find(R"("name":"Late")")!=std::string::npos,"playlists in JSON");
        check(!library.order("999") && !library.order("x"),"unknown playlist");
    }
    {
        Library library(music,home);
        check(library.track(a)->title=="Aurora" && library.track(a)->artist=="Band" && library.track(c),"index persists");
        check(library.order(playlist)->size()==1000 && library.json().find(R"("name":"Late")")!=std::string::npos,
              "playlists persist");
        // Rewriting a file refreshes its tags unless the user edited them.
        write(music/"a.mp3",tagged("Changed","Tag")+std::string(10,'\0'));
        write(music/"b.mp3",tagged("Zulu","Herd")+std::string(10,'\0'));
        fs::remove(music/"c.mp3");
        library.rescan();
        check(library.track(a)->title=="Aurora" && library.track(b)->title=="Zulu","rescan keeps edits");
        check(!library.track(c) && *library.order(playlist)==std::vector<int>({b,b}),"missing files leave playlists");
        write(music/"e.mp3",tone);
        library.rescan();
        int e=library.findFile("e.mp3");
        check(e>c,"new IDs continue");
        check(library.remove(e)==204 && !fs::exists(music/"e.mp3") && library.remove(e)==404,"delete");
        check(library.deletePlaylist(int(std::stoi(playlist)))==204 && !library.order(playlist),"delete playlist");
        fs::remove(home/"library.tsv");
        fs::remove(home/"playlists.tsv");
    }
    Library fresh(music,{});
    check(fresh.order("library")->size()==5,"rebuild without an index");
}

void checkGroups(const fs::path& dir) {
    auto audio=read("tests/tone.mp3").substr(45);
    auto song=[&](const std::string& title,const std::string& artist,const std::string& album,const std::string& number) {
        return tag(3,frame3("TIT2","\x03"+title)+frame3("TPE1","\x03"+artist)+frame3("TALB","\x03"+album)+
                     frame3("TRCK","\x03"+number))+audio;
    };
    auto music=dir/"groups";
    fs::create_directories(music);
    write(music/"1.mp3",song("Zeta","Band","Second","1"));
    write(music/"2.mp3",song("Alpha","Band","Second","2/9"));
    write(music/"3.mp3",song("Mid","Band","First","10"));
    write(music/"4.mp3",song("Other","Solo","Second","3"));
    write(music/"5.mp3",song("Loose","Band","First",""));
    Library library(music,dir/"groupshome");
    int f[6];
    for (int i=1;i<=5;++i) f[i]=library.findFile(std::to_string(i)+".mp3");
    check(library.track(f[2])->number==2 && library.track(f[5])->number==0 &&
          library.json().find("\"number\":10")!=std::string::npos,"track numbers in the index");
    check(*library.order("artist:Band")==std::vector<int>({f[3],f[5],f[1],f[2]}),"artist order by album and number");
    check(*library.order("album:Second")==std::vector<int>({f[1],f[2],f[4]}),"album order by number");
    check(!library.order("artist:Nobody") && !library.order("album:"),"empty groups");
    {
        Music player(library,3);
        auto has=[&](const std::string& value){ return player.status().find(value)!=std::string::npos; };
        auto list=[](std::initializer_list<int> ids) {
            std::string text="\"next\":[";
            for (int id:ids) text+=(text.back()=='[' ? "" : ",")+std::to_string(id);
            return text+"]";
        };
        check(player.control("source","artist:Band") && has(R"("source":"artist:Band")") && has(R"("count":4)") &&
              has("\"current\":"+std::to_string(f[3])),"play an artist");
        check(has(list({f[5],f[1],f[2]})),"up next");
        check(player.control("select",std::to_string(f[2])) && has(list({})),"nothing after the last track");
        check(player.control("repeat","all") && has(list({f[3],f[5],f[1]})),"up next wraps with repeat all");
        check(player.control("source","album:Second") && has(R"("source":"album:Second")") && has(R"("count":3)"),
              "play an album");
        check(!player.control("source","artist:Nobody") && !player.control("source","genre:x"),"reject unknown groups");
        check(library.remove(std::vector<int>{f[4],f[5],999})==204 && !library.track(f[4]) && !library.track(f[5]) &&
              !fs::exists(music/"4.mp3") && has(R"("count":2)"),"bulk delete");
        check(library.remove(std::vector<int>{999})==404,"bulk delete of missing tracks");
    }
    // Indexes from 1.1.11 have no track numbers. Read them once and keep edited details.
    auto old=dir/"migrate";
    fs::create_directories(old);
    write(old/"m.mp3",song("Tagged","A","B","7"));
    struct stat info{};
    stat((old/"m.mp3").c_str(),&info);
    write(dir/"migratehome/library.tsv","");
    fs::create_directories(dir/"migratehome");
    write(dir/"migratehome/library.tsv","fireplace-library\t1\t5\n3\tm.mp3\tEdited\t\t\t-1\t"+
          std::to_string(info.st_size)+"\t"+std::to_string(info.st_mtime)+"\t100\t\t\t1\n");
    {
        Library migrated(old,dir/"migratehome");
        auto t=migrated.track(3);
        check(t && t->number==7 && t->title=="Edited" && t->added==100,"migrate a version 1 index");
    }
    check(read(dir/"migratehome/library.tsv").rfind("fireplace-library\t2\t5\n",0)==0,"save version 2");
}

void checkSeek(const fs::path& dir) {
    auto music=dir/"seek";
    fs::create_directories(music);
    fs::copy_file("tests/tone.mp3",music/"tone.mp3");
    Library library(music,{});
    Music player(library,1);
    auto has=[&](const std::string& value){ return player.status().find(value)!=std::string::npos; };
    // Count audible frames until playback stops. The fixture is 350 ms of sine.
    auto heard=[&] {
        size_t frames=0;
        for (int i=0; i<3000 && has(R"("playing":1)"); ++i) {
            std::array<float,1024> buffer{};
            player.mix(buffer.data(),512);
            for (size_t f=0; f<512; ++f) if (std::abs(buffer[2*f])>1e-4f) ++frames;
            SDL_Delay(1);
        }
        return frames;
    };
    check(player.control("play",""),"play the whole track");
    auto full=heard();
    check(!player.control("seek","x") && !player.control("seek","-1") && !player.control("seek","1.5") &&
          !player.control("seek",""),"seek validation");
    check(player.control("seek","200") && has(R"("paused":1)") && has(R"("elapsed":0.2)"),
          "seeking while stopped pauses at the position");
    check(player.control("play","") && has(R"("playing":1)"),"resume after seeking");
    auto rest=heard();
    check(full>12000 && rest>3000 && rest*10<full*6,"seeking skips the start of the track");
    check(player.control("play","") && player.control("seek","100") && has(R"("playing":1)"),"seeking keeps playing");
    auto later=heard();
    check(later>rest && later<full,"seek while playing");
    check(player.control("seek","5000") && player.control("play",""),"seek past the end");
    for (int i=0; i<500 && has(R"("playing":1)"); ++i) SDL_Delay(2);
    check(has(R"("playing":0)") && has(R"("failed":0)"),"a position past the end finishes the track");
}

void checkPlayback(const fs::path& dir) {
    auto music=dir/"play";
    fs::create_directories(music);
    for (auto name:{"1.mp3","2.mp3","3.mp3","4.mp3"}) fs::copy_file("tests/tone.mp3",music/name);
    Library library(music,dir/"playhome");
    Music player(library,7);
    auto has=[&](const std::string& value){ return player.status().find(value)!=std::string::npos; };
    auto ids=*library.order("library");
    check(ids.size()==4 && has(R"("count":4)") && has("\"current\":"+std::to_string(ids[0])),"library order");
    check(player.control("select",std::to_string(ids[2])) && has("\"current\":"+std::to_string(ids[2])),"select by ID");
    check(player.control("select","4.mp3") && has("\"current\":"+std::to_string(ids[3])),"select by legacy name");
    check(!player.control("select","99") && !player.control("select","x.mp3"),"reject unknown tracks");
    check(player.control("next","") && has("\"current\":"+std::to_string(ids[0])),"next wraps");
    check(player.control("shuffle","1") && has(R"("shuffle":1)") && has("\"current\":"+std::to_string(ids[0])) &&
          has(R"("position":0)"),"shuffle keeps the current track first");
    std::set<std::string> seen;
    for (int i=0;i<4;++i) {
        auto s=player.status();
        auto at=s.find("\"current\":")+10;
        seen.insert(s.substr(at,s.find(',',at)-at));
        player.control("next","");
    }
    check(seen.size()==4,"shuffled order visits every track");
    check(player.control("shuffle","0") && has(R"("shuffle":0)"),"unshuffle");
    auto [status,list]=library.createPlaylist("Two");
    check(status==200 && library.addToPlaylist(list,{ids[3],ids[1]})==204,"playlist");
    check(player.control("source",std::to_string(list)) && has("\"source\":\""+std::to_string(list)+"\"") &&
          has(R"("count":2)") && has("\"current\":"+std::to_string(ids[3])),"play a playlist");
    check(player.control("play","") && has(R"("playing":1)"),"start");
    check(library.removeFromPlaylist(list,0)==204 && has("\"current\":"+std::to_string(ids[1])) && has(R"("count":1)"),
          "edits move past a removed track");
    check(library.remove(ids[1])==204 && has(R"("count":0)") && has(R"("playing":0)") && has(R"("current":0)"),
          "deleting the last entry stops");
    check(library.deletePlaylist(list)==204 && has(R"("source":"library")") && has(R"("count":3)"),
          "deleted playlist falls back to the library");
    check(player.control("play",std::to_string(ids[2])) && has(R"("playing":1)") &&
          has("\"current\":"+std::to_string(ids[2])),"play a track directly");
    check(player.control("stop","") && has(R"("elapsed":0.0)") && has(R"("libraryRevision":)"),"status fields");
}
} // namespace

int main() {
    auto dir=(fs::temp_directory_path()/"fireplace-library-XXXXXX").string();
    check(mkdtemp(dir.data())!=nullptr,"test directory");
    struct Cleanup {
        std::string path;
        ~Cleanup() { fs::remove_all(path); }
    } cleanup{dir};
    try {
        checkText();
        checkTags();
        checkLibrary(dir);
        check(SDL_Init(0)==0,"SDL startup");
        checkPlayback(dir);
        checkGroups(dir);
        checkSeek(dir);
        SDL_Quit();
    } catch (const std::exception& e) {
        std::cerr<<"Library test failed: "<<e.what()<<'\n';
        return 1;
    }
    std::cout<<"Library and playlist tests passed.\n";
}
