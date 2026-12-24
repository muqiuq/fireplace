#include "gl.hpp"
#include "hearth.hpp"
#include "lettering.hpp"
#include "renderer.hpp"
#include "space.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

// Carmelo's Chicken Casino on the display. Everything here is drawn from the
// view alone, so a frame never changes the game.

namespace {
// Pictures, rounded boxes, glows and text in one program, so that the whole
// slot machine needs only a few draw calls.
constexpr auto slotVertex = R"(
in vec2 position;
in vec2 place;
in vec4 shape;
in vec4 tint;
out vec2 local;
out vec4 box;
out vec4 paint;
void main() {
    gl_Position = vec4(position,0.0,1.0);
    local = place;
    box = shape;
    paint = tint;
}
)";
constexpr auto slotFragment = R"(
in vec2 local;
in vec4 box;
in vec4 paint;
out vec4 color;
uniform sampler2D picture;
uniform sampler2D glyphs;
void main() {
    vec4 image = texture(picture,local);
    float ink = texture(glyphs,local).r;
    vec4 flatColor = vec4(paint.rgb,1.0)*paint.a;
    if (box.w<0.5) {
        // Reels show only the part of a picture between two heights.
        float inside = box.y>box.x ? step(box.x,gl_FragCoord.y)*step(gl_FragCoord.y,box.y) : 1.0;
        color = image*flatColor*inside;
    } else if (box.w>2.5) color = flatColor*ink;
    else {
        float radius = box.w<1.5 ? box.z : 0.35*min(box.x,box.y);
        vec2 edge = abs(local)-box.xy+radius;
        float distance = length(max(edge,0.0))+min(max(edge.x,edge.y),0.0)-radius;
        float glow = 1.0-clamp(distance/box.z,0.0,1.0);
        color = flatColor*(box.w<1.5 ? clamp(0.5-distance,0.0,1.0) : glow*glow);
    }
}
)";

using Slot=SlotMachine;
using Phase=Slot::Phase;
using Party=Slot::Party;
using Laid=Slot::Laid;
using Mini=Slot::Mini;
using Surprise=Slot::Surprise;
constexpr float pi=3.14159265f;

struct Paint { float r=1, g=1, b=1, a=1; };
constexpr Paint gold{1,.68f,.4f,1}, yellow{1,.84f,.1f,1}, cream{1,.95f,.9f,1}, muted{.78f,.71f,.66f,1}, ink{.13f,.09f,.12f,1};
Paint fade(Paint p,float a) { p.a*=a; return p; }
Paint blend(Paint a,Paint b,float t) {
    t=std::clamp(t,0.f,1.f);
    return {a.r+(b.r-a.r)*t,a.g+(b.g-a.g)*t,a.b+(b.b-a.b)*t,a.a+(b.a-a.a)*t};
}

// Pictures in slot.png: 24 small ones, then eight poses of Carmelo, the landscape,
// four more poses for the overrun, and 16 more small ones.
// The small ones start with the machine's own symbols.
enum Picture { GoldenEgg=14, FriedEgg, BoiledEgg, EasterEgg, Star,
               Normal=32, Squawk, Spa, Burnt, Flying, Pushing, Naked, Proud,
               Scarecrow=48, Henhouse, House, Church, Hay, Dung, Nest, Parachute,
               Headless=56, Crazy, Disco, Laying,
               LooseHead=65, Basket, Chick, StripedEgg, DottedEgg, BadEgg, Note, DiscoBall, Speaker, Crown, Splat };

// A repeatable value between 0 and 1.
float scatter(int i,int salt) {
    float v=std::sin(i*12.9898f+salt*78.233f)*43758.547f;
    return v-std::floor(v);
}
int eggPicture(int n) { constexpr int kinds[]={Slot::Egg,StripedEgg,Slot::Egg,DottedEgg,Slot::Egg}; return kinds[size_t(n)%5]; }
float smooth(float t) { t=std::clamp(t,0.f,1.f); return t*t*(3-2*t); }
// From large to its size, with a small bounce.
float slam(float t) {
    if (t<=0) return 0;
    return t<.12f ? 2.6f-1.75f*t/.12f : 1-.15f*std::exp(-(t-.12f)*14)*std::cos((t-.12f)*32);
}
float pop(float t) { return t<=0 ? 0 : t<.16f ? 1.25f*t/.16f : 1+.25f*std::exp(-(t-.16f)*10)*std::cos((t-.16f)*22); }

// The four lanes of the quick games
constexpr Paint laneColors[]={{1,.4f,.32f,1},{.35f,.72f,1,1},{.45f,.88f,.42f,1},{.95f,.58f,1,1}};
constexpr Paint skins[]={{1,1,1,1},{1,.72f,.55f,1},{.85f,1,.8f,1},{1,.8f,1,1}};

template<size_t N> const char* pick(const char* const (&lines)[N],int n) {
    return lines[size_t(scatter(n,7)*float(N)*.9999f)];
}

// What Carmelo has to say on the board.
const char* remark(const Slot::View& v) {
    int n=int(v.serial);
    auto both=[&](int symbol) {
        int found=0;
        for (const auto& r:v.reels) found+=!r.moving && (r.symbol==symbol || r.symbol==Slot::Carmelo);
        return found>=2;
    };
    if (v.phase==Phase::Fox) return v.shooed>=0 ? "And stay out!" : "A FOX! A FOX!";
    if (v.phase==Phase::Ready) return "Ooh!\nA game!";
    if (v.phase==Phase::Show)
        return v.party==Party::Overrun ? "Oh no.\nI know them." : v.party==Party::Basket ? "Who has to\ncatch those?" : v.party==Party::Fry ? "Can’t we talk\nabout this?" : v.party==Party::Throw ? "I’m afraid\nof heights!" : "Not in front\nof everyone!";
    if (v.phase==Phase::Spin) {
        if (v.elapsed>Slot::holdFrom+.1) {
            if (both(Slot::Pan)) return "Let go of\nthe pans. Now.";
            if (both(Slot::Sling)) return "I get dizzy\neasily.";
            if (both(Slot::Egg)) return "Oh. I feel\nsomething…";
            if (both(Slot::Hen)) return "Don’t call them.\nThey’re crazy.";
            if (both(Slot::Corn)) return "Corn! CORN!";
            constexpr const char* lines[]={"Hold! HOLD!\n…hold what?","Not the pans.\nPlease.","Keep the eggs!\nTrust me."};
            return pick(lines,n);
        }
        if (v.naked) return "DON’T LOOK!";
        constexpr const char* odd[]={"","Who sat on\nthe switch?","NOT AGAIN!","Mom said she’d\nstay at home!","Every day.\nEVERY day.",
            "Not now, Kevin.\nI’m working.","Oh! My song!","Hey! Those are\nrelatives!","That’s Mom.\nShe’s jogging."};
        if (v.surprise!=Surprise::None && v.elapsed>.7f) return odd[int(v.surprise)];
        constexpr const char* lines[]={"Not the pan,\nnot the pan…","I can’t look.","Round and round.\nLike my uncle.",
            "Big money!\nSmall chicken!","Say egg.\nCome on. Egg.","I have\na family."};
        return pick(lines,n);
    }
    if (v.played && v.at<6) {
        if (v.party==Party::Fry) return v.burned ? "It’s called\na tan." : "I saw a light.\nIt was yellow.";
        if (v.party==Party::Throw) return "Never again.\nNEVER again.";
        if (v.party==Party::Egg) return "You didn’t\nsee anything.";
        if (v.party==Party::Overrun) return nullptr;
        if (v.party==Party::Basket) return "I have yolk\neverywhere.";
        if (v.three==Slot::Feather) return "DON’T LOOK!";
        if (v.three==Slot::Corn) return "Mine!\nALL MINE!";
        if (v.mini==Mini::Whack) return v.treatTenths>=3 ? "I never liked\nthat guy." : "We don’t even\nlook alike!";
        if (v.mini==Mini::Race) return v.treatTenths>1 ? "That was\nmy aunt!" : "She was thinking\nabout corn.";
        if (v.mini==Mini::Buckets) return v.treatTenths>1 ? "How did\nyou know?" : "It smells of\nfeet in there.";
        if (v.mini==Mini::Tower) return v.treatTenths>2 ? "Mom always said\nI’d go high." : "I was at the\nbottom. Ouch.";
        if (v.mini==Mini::Choir) return v.treatTenths>2 ? "I cried.\nA little." : "The neighbours\ncalled.";
        if (v.mini==Mini::Slaughter) return v.treatTenths>2 ? "I only do\nthe paperwork." : "I left the\ndoor open.";
        if (v.mini==Mini::Road) return v.treatTenths>5 ? "And why did I?\nNobody knows." : "I saw a\nbumper sticker.";
        if (v.won) {
            constexpr const char* lines[]={"Winner, winner…\nwait. NO.","We’re rich!\nWell, you are.","I helped.","Buy me\nsome corn."};
            return pick(lines,n);
        }
        if (v.landing==Slot::Cherry) return "Money back?\nCheapskate.";
        if (v.landing==Slot::Carmelo) return "Move over.\nI’m the joker!";
        if (v.landing==Slot::Rotten) return "That wasn’t me.";
        if (v.landing==Slot::Fox) return v.shooed>=0 ? "My hero!" : "Thanks\nfor nothing.";
        if (v.pair>=0 && !v.won && !v.ringWin) {
            constexpr const char* lines[]={"Don’t spend it\nall at once.","It’s something.\nIt’s not much.","We take\nwhat we get.","Ka-ching!\nA very small one."};
            return pick(lines,n);
        }
        constexpr const char* lines[]={"The fox\nrigged it.","That was\nthe good wing.","Money is just\nchicken feed.",
            "You were close.\nNot really.","Feather-light,\nhe said.","Try the other\nfinger."};
        return pick(lines,n);
    }
    if (v.losses>=10) return "I need\na union.";
    // Small talk while nobody plays, with pauses.
    int turn=int(v.time/11);
    if (std::fmod(v.time,11.)>6) return nullptr;
    if (v.naked) return "It’s a bit\nfresh in here.";
    if (v.losses>=5) return "You can do this\nwithout me, right?";
    constexpr const char* lines[]={"I studied law\nfor this.","Go on, spin.\nI need the money.","Don’t look\nat the pan.","Is it warm\nin here?",
        "You smell like\nfried food.","My agent said\n“light comedy”.","I have\na family.","Cluck."};
    return lines[turn%8];
}
} // namespace

// Collects shapes in pixels from the top left. Text and picture changes flush.
struct Renderer::SlotPainter {
    static constexpr int unit=9; // Units 0 to 8 belong to the fire and videos.
    Renderer& r;
    int width, height;
    std::vector<float> data;
    unsigned picture=0;
    int below=0;                 // Pixels under the picture on an upright screen

    void corner(float px,float py,float u,float v,const float (&shape)[4],Paint p) {
        data.insert(data.end(),{2*px/width-1,1-2*py/height,u,v,shape[0],shape[1],shape[2],shape[3],p.r,p.g,p.b,p.a});
    }
    void quad(float x,float y,float halfW,float halfH,float angle,const float (&uv)[4],
              const float (&shape)[4],Paint p) {
        float c=std::cos(angle), s=std::sin(angle);
        for (int k:{0,1,2,2,1,3}) {
            float u=k&1 ? 1.f : -1.f, v=k&2 ? 1.f : -1.f;
            corner(x+u*halfW*c-v*halfH*s,y+u*halfW*s+v*halfH*c,u<0 ? uv[0] : uv[2],v<0 ? uv[1] : uv[3],shape,p);
        }
    }
    void box(float x,float y,float w,float h,float radius,Paint p,float angle=0) {
        w*=0.5f; h*=0.5f;
        quad(x,y,w+1,h+1,angle,{-w-1,-h-1,w+1,h+1},{w,h,std::min({radius,w,h}),1},p);
    }
    void line(float x1,float y1,float x2,float y2,float thick,Paint p) {
        box((x1+x2)/2,(y1+y2)/2,std::hypot(x2-x1,y2-y1)+thick,thick,thick/2,p,std::atan2(y2-y1,x2-x1));
    }
    void glow(float x,float y,float w,float h,float blur,Paint p) {
        w*=0.5f; h*=0.5f;
        quad(x,y,w+blur,h+blur,0,{-w-blur,-h-blur,w+blur,h+blur},{w,h,blur,2},p);
    }
    // From one color at the top to another at the bottom.
    void slope(float top,float bottom,Paint a,Paint b) {
        for (int k:{0,1,2,2,1,3})
            corner(k&1 ? float(width) : 0,k&2 ? bottom : top,0,0,{1e5f,1e5f,0,1},k&2 ? b : a);
    }
    // A plain triangle. Its edges are rough, so cover them.
    void triangle(float x1,float y1,float x2,float y2,float x3,float y3,Paint p) {
        for (auto [x,y]:{std::pair{x1,y1},{x2,y2},{x3,y3}}) corner(x,y,0,0,{1e5f,1e5f,0,1},p);
    }
    // Top and bottom clip the picture in pixels. A negative width mirrors it.
    void cut(int index,float x,float y,float w,float h,float angle=0,Paint p={},float top=0,float bottom=0) {
        // Column, row and size in cells of 256 pixels. The sheet has 8 by 12.
        int column, row, size=1;
        if (index<32) { column=index%8; row=index/8; }
        else if (index<48) { size=2; column=(index-32)%4*2; row=3+(index-32)/4*2; }
        else if (index<56) { column=index-48; row=7; }
        else if (index<64) { size=2; column=(index-56)*2; row=8; }
        else { column=(index-64)%8; row=10+(index-64)/8; }
        constexpr float e=.001f;
        float u=column/8.f, v=1-row/12.f;
        quad(x,y,w/2,h/2,angle,{u+e,v-e,u+size/8.f-e,v-size/12.f+e},{below+height-bottom,below+height-top,0,0},p);
    }
    void art(int index,float x,float y,float size,float angle=0,Paint p={}) { cut(index,x,y,size,size,angle,p); }
    void use(unsigned texture) {
        if (picture!=texture) flush();
        picture=texture;
    }
    static int whole(float size) { return std::max(6,int(std::lround(size))); }
    static int margin(int pixels) { return std::max(1,pixels/8); }
    Text& letters(const std::string& value,int pixels) {
        auto& t=r.texts[std::to_string(pixels)+' '+value];
        t.unused=0;
        if (t.texture) return t;
        auto line=lettering::line(value,pixels);
        t.width=line.width;
        t.height=line.height;
        glActiveTexture(GL_TEXTURE0+unit+1);
        glGenTextures(1,&t.texture);
        glBindTexture(GL_TEXTURE_2D,t.texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        glTexImage2D(GL_TEXTURE_2D,0,GL_R8,t.width,t.height,0,GL_RED,GL_UNSIGNED_BYTE,line.mask.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT,4);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        return t;
    }
    float measure(const std::string& value,float size) {
        int pixels=whole(size);
        return float(letters(value,pixels).width-2*margin(pixels));
    }
    // Align -1 starts at x, 0 centers on it and 1 ends there. Zoom scales the finished letters.
    float text(const std::string& value,float x,float y,float size,int align,Paint p,float room=1e6f,float zoom=1,float angle=0) {
        int pixels=whole(size);
        auto& t=letters(value,pixels);
        flush();
        glActiveTexture(GL_TEXTURE0+unit+1);
        glBindTexture(GL_TEXTURE_2D,t.texture);
        float scale=std::min(1.f,room/t.width)*zoom, w=t.width*scale, h=t.height*scale;
        // Whole pixels keep unscaled letters sharp.
        float left=x-w*(align+1)*0.5f+align*margin(pixels)*scale, top=y-h/2;
        if (zoom==1 && angle==0) { left=std::round(left); top=std::round(top); }
        quad(left+w/2,top+h/2,w/2,h/2,angle,{0,0,1,1},{0,0,0,3},p);
        flush();
        return w;
    }
    // Readable on any background.
    void bold(const std::string& value,float x,float y,float size,int align,Paint p,float room=1e6f,float zoom=1) {
        float d=std::max(1.f,size*.045f);
        for (auto [dx,dy]:{std::pair{d,d},{-d,d},{d,-d},{-d,-d}}) text(value,x+dx,y+dy,size,align,fade(ink,p.a*.8f),room,zoom);
        text(value,x,y,size,align,p,room,zoom);
    }
    // For numbers that change all the time: one texture per character, not per value.
    void digits(const std::string& value,float x,float y,float size,Paint p) {
        std::vector<std::string> parts;
        for (size_t i=0; i<value.size();) {
            unsigned char lead=static_cast<unsigned char>(value[i]);
            size_t n=lead>=0xf0 ? 4 : lead>=0xe0 ? 3 : lead>=0xc0 ? 2 : 1;
            parts.push_back(value.substr(i,n));
            i+=n;
        }
        float wide=0;
        for (const auto& c:parts) wide+=measure(c,size)+size*.05f;
        x-=wide/2;
        for (const auto& c:parts) {
            bold(c,x,y,size,-1,p);
            x+=measure(c,size)+size*.05f;
        }
    }
    void flush() {
        if (data.empty()) return;
        glActiveTexture(GL_TEXTURE0+unit);
        glBindTexture(GL_TEXTURE_2D,picture);
        glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(data.size()*sizeof(float)),data.data(),GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES,0,GLsizei(data.size()/12));
        data.clear();
    }
};

struct Renderer::SlotScene {
    SlotPainter& p;
    const Slot::View& v;
    float W, H, time, at;
    unsigned hearth, pictures;

    void backdrop(Paint light) {
        // The hearth without its fire, cropped like the fire itself.
        float ratio=W/H/hearth::aspect, sx=std::min(1.f,ratio)/2, sy=std::min(1.f,1/ratio)/2;
        p.use(hearth);
        p.quad(W/2,H/2,W/2,H/2,0,{.5f-sx,.5f+sy,.5f+sx,.5f-sy},{0,0,0,0},light);
        p.use(pictures);
    }
    void rays(float x,float y,float speed,Paint color) {
        for (int i=0; i<12; ++i) {
            float a=i*pi/6+time*speed, far=std::hypot(W,H)*.5f;
            p.box(x+std::cos(a)*far/2,y+std::sin(a)*far/2,far,H*.07f,0,color,a);
        }
    }
    // The bubble's tail points down at x and y. Side -1 puts the text to the left of it.
    void bubble(const char* words,float x,float y,float size,int side=0,float age=1) {
        if (!words) return;
        std::string all(words);
        auto cut=all.find('\n');
        std::string lines[]={all.substr(0,cut),cut==std::string::npos ? "" : all.substr(cut+1)};
        int n=lines[1].empty() ? 1 : 2;
        float w=p.measure(lines[0],size);
        if (n==2) w=std::max(w,p.measure(lines[1],size));
        w+=size*1.3f;
        float h=size*(n*1.2f+.75f), grow=pop(age*1.2f);
        if (grow<=0) return;
        float cx=std::clamp(x+side*(w/2-size*1.2f),w/2+size*.3f,W-w/2-size*.3f), cy=std::max(h/2+size*.2f,y-size*.55f-h/2);
        Paint white{1,.99f,.96f,1};
        for (int layer=0; layer<2; ++layer) {
            float edge=layer ? 0 : size*.16f;
            Paint c=layer ? white : ink;
            p.box(cx,cy,(w+edge)*grow,(h+edge)*grow,size*.6f,c);
            p.box(x,cy+h/2*grow,size*.55f+edge*.7f,size*.55f+edge*.7f,size*.05f,c,pi/4);
        }
        p.box(cx,cy,(w-size*.1f)*grow,(h-size*.1f)*grow,size*.55f,white);
        if (age>.12f) for (int i=0; i<n; ++i) p.text(lines[i],cx,cy+(i-(n-1)*.5f)*size*1.2f,size,0,ink);
    }
    void banner(float y,Paint tone,float size=.05f) {
        float wide=std::min(p.measure(v.message,H*size),W*.92f);
        p.box(W/2,y,wide+H*.06f,H*size*1.75f,H*size*.8f,{.05f,.03f,.06f,.72f});
        p.text(v.message,W/2,y,H*size,0,tone,W*.92f);
    }
    void confetti(float since,int count,bool golden) {
        for (int i=0; i<count; ++i) {
            float t=(since-(golden ? 6.f : 1.3f)*scatter(i,1))/(1.7f+1.3f*scatter(i,2));
            if (t<=0 || t>=1) continue;
            float size=H*(.05f+.03f*scatter(i,3));
            int kind=golden ? (i%3 ? Star+i%4 : int(GoldenEgg)) : Star+int(scatter(i,4)*5.99f);
            p.art(kind,W*scatter(i,5),(H+2*size)*t-size,size,4*pi*t*(i&1 ? 1 : -1),{1,1,1,std::min(1.f,(1-t)*5)});
        }
    }
    void prize(float y) {
        float size=pop(at-.15f);
        if (size<=0) return;
        p.glow(W/2,y,H*.5f,H*.06f,H*.16f,{.05f,.02f,.05f,.75f});
        if (v.potWon) p.bold("WITH THE WHOLE POT!",W/2,y-H*.105f,H*.06f,0,cream,W*.9f);
        p.bold(Slot::credits(v.prize),W/2,y,H*.15f,0,yellow,W*.94f,size);
    }

    void board();
    void intro();
    void fry(bool overFire);
    void toss();
    void nest();
    void reel(const Slot::Reel& r,float x,float y,float w,float h,float pitch,float size,Paint paper);
    void shade(float x,float y,float w,float h);
    void basket(float x,float y,float size,int eggs);
    void wheel();
    void overrun();
    void rain();
    void nonsense(float bx,float stage,float cx,float floor,float big);
    float laneX(double lane) const { return W/2+float(lane-1.5)*std::min(W*.22f,H*.42f); }
    void clock(double left,double whole);
    void vehicle(float x,float y,float way,int kind,float a);
    void quick();
    void whack();
    void race();
    void buckets();
    void road();
    void tower();
    void choir();
    void slaughter();
    void table();
    void treasure(const std::string& words,float x,float y,float size,float zoom=1,float room=1e6f,float angle=0);
    void rocket(float x,float y,float age,int seed);
    void monarch(float x,float y,float size,float drop,float zoom);
    void audience(float top,float joy);
    void winner();
    void worth();
    Renderer& r() const { return p.r; }
    template<class Draw> void paint(const Draw& draw);
    void sovereign(float x,float y,float size,float drop,float burn,float angle);
    void burning(const std::string& words,float y,float size,float zoom,float room);
    void emperor();
    void fortune();
};

void Renderer::SlotScene::board() {
    bool spinning=v.phase==Phase::Spin, fresh=v.phase==Phase::Idle && v.played;
    float since=fresh || v.phase==Phase::Show || v.phase==Phase::Ready ? at : -1;
    bool win=since>=0 && (v.won || (fresh && (v.three==Slot::Corn || v.prize>0 || v.treatTenths>=5)));
    backdrop({.4f,.36f,.4f,1});

    bool tall=W<1.35f*H;
    float side=tall ? std::min(.92f*W,.56f*H) : .8f*H;
    float bx=W/2, by=tall ? .5f*H : .45f*H;
    if (spinning && v.surprise==Surprise::Quake) for (int i=0; i<4; ++i)
        if (float t=float(v.elapsed)-.4f-.75f*i; t>0) {
            by+=H*.02f*std::exp(-t*7)*std::cos(t*38);
            bx+=H*.006f*std::exp(-t*7)*std::sin(t*31);
        }
    float step=side*.95f/6, cell=step*.92f;
    p.glow(bx,by,side*.9f,side*.9f,side*.1f,{1,.55f,.1f,.28f+.1f*std::sin(time*2)});
    p.box(bx,by,side,side,side*.045f,{.21f,.115f,.29f,1});

    // The ring, clockwise from the top left.
    auto place=[&](int i,float& x,float& y) {
        int column=i<6 ? i : i<11 ? 5 : i<16 ? 15-i : 0;
        int row=i<6 ? 0 : i<11 ? i-5 : i<16 ? 5 : 20-i;
        x=bx+(column-2.5f)*step;
        y=by+(row-2.5f)*step;
    };
    std::array<float,Slot::fields> lit{};
    if (spinning) {
        // Fields stay warm for a moment, so a fast light leaves a trail.
        int now=int(Slot::stepsAt(v.elapsed,v.steps)), start=v.light-now;
        for (int k=now-1; k>=std::max(0,now-8); --k) {
            float age=float(v.elapsed-Slot::stepTime(k+1,v.steps));
            int i=((start+k)%20+20)%20;
            lit[size_t(i)]=std::max(lit[size_t(i)],.6f*(1-age/.14f));
        }
    }
    auto drawCell=[&](int i,bool front) {
        float x,y;
        place(i,x,y);
        int symbol=Slot::ring[size_t(i)];
        bool current=i==v.light && v.played;
        if (current!=front) return;
        float size=cell, picture=cell*(symbol==Slot::Carmelo ? .95f : .8f);
        if (!current) {
            bool mine=symbol>=Slot::Lemon && symbol<=Slot::Bell && v.picks>>(symbol-Slot::Lemon)&1;
            Paint base=symbol==Slot::Carmelo ? Paint{1,.84f,.2f,.2f} : symbol==Slot::Fox ? Paint{1,.35f,.15f,.22f} :
                symbol==Slot::Rotten ? Paint{.55f,.8f,.2f,.2f} : mine ? Paint{1,.68f,.4f,.34f} : Paint{1,1,1,.07f};
            p.box(x,y,size,size,size*.15f,base);
            if (float a=lit[size_t(i)]; a>0) p.box(x,y,size,size,size*.15f,fade(yellow,a));
        } else {
            Paint fill{1,.84f,.1f,.95f};
            float scale=1.08f;
            if (v.landed && v.won) {
                fill={.05f,.72f,.32f,1};
                if (since>=0 && since<1.8f) scale=1.08f+.07f*(1-std::cos(since/.6f*2*pi));
            } else if (v.landed && v.marks>>i&1) {
                fill={.6f,.3f,1,1};
                if (since>=0 && since<1.8f) scale=1.12f+.1f*(1-std::cos(since/.4f*2*pi));
            } else if (v.landed && symbol!=Slot::Cherry && symbol!=Slot::Carmelo)
                fill=symbol==Slot::Rotten ? Paint{.45f,.62f,.16f,1} : symbol==Slot::Fox ? Paint{.85f,.3f,.1f,1} : Paint{.62f,.22f,.22f,1};
            size*=scale;
            picture*=scale;
            p.glow(x,y,size,size,size*.35f,fade(fill,.75f));
            p.box(x,y,size+3,size+3,size*.16f,{1,1,1,.95f});
            p.box(x,y,size,size,size*.15f,fill);
        }
        p.art(symbol,x,y,picture);
        if (v.marks>>i&1) {
            // A quick game waits here.
            float beat=1+.12f*std::sin(time*6+i), mx=x+size*.33f, my=y-size*.33f, m=cell*.36f*beat;
            p.glow(mx,my,m*.4f,m*.4f,m*.8f,{.75f,.4f,1,.7f});
            p.box(mx,my,m,m,m/2,{1,1,1,1});
            p.box(mx,my,m*.86f,m*.86f,m/2,{.55f,.22f,.95f,1});
            p.text("?",mx,my,cell*.27f,0,{1,1,1,1});
        }
    };
    for (int i=0; i<Slot::fields; ++i) drawCell(i,false);

    // The stage: the pot, three working reels and what is held.
    float stage=step*4-(step-cell);
    p.box(bx,by,stage,stage,stage*.05f,{.115f,.075f,.2f,1});
    float potY=by-stage*.385f;
    p.glow(bx-stage*.27f,potY,stage*.05f,stage*.05f,stage*.13f,{1,.8f,.25f,.3f+.1f*std::sin(time*2.6f)});
    p.art(Nest,bx-stage*.27f,potY+stage*.03f,stage*.21f);
    p.art(GoldenEgg,bx-stage*.27f,potY-stage*.035f,stage*.125f,.08f*std::sin(time*2));
    p.text("THE POT",bx-stage*.13f,potY-stage*.045f,stage*.055f,-1,muted);
    p.text(Slot::credits(v.pot),bx-stage*.13f,potY+stage*.03f,stage*.09f,-1,yellow,stage*.6f);

    float reelW=stage*.285f, reelH=stage*.44f, reelY=by-stage*.02f, pitch=stage*.25f;
    bool triple=v.landed && v.three>=0 && v.party!=Party::Basket;
    float flash=triple ? .5f+.5f*std::cos(time*12) : 0;
    p.box(bx,reelY,stage*.95f,reelH+stage*.05f,stage*.04f,triple ? blend({1,.84f,.2f,.6f},{1,.35f,.2f,1},flash) : Paint{1,.84f,.2f,.4f});
    p.box(bx,reelY,stage*.95f-4,reelH+stage*.05f-4,stage*.04f,{.06f,.035f,.11f,1});
    for (int i=0; i<3; ++i) {
        const auto& r=v.reels[size_t(i)];
        float x=bx+(i-1)*stage*.31f;
        bool kept=r.held && spinning;
        if (i==1 && v.wild) {
            float hop=spinning ? .03f*std::abs(std::sin(time*8)) : 0;
            p.box(x,reelY,reelW,reelH,stage*.02f,{1,.86f,.35f,1});
            p.art(Slot::Carmelo,x+stage*.01f,reelY-stage*(.04f+hop),stage*.33f,.06f*std::sin(time*4));
            p.text("WILD",x,reelY+stage*.155f,stage*.065f,0,{.75f,.2f,.1f,1});
        } else {
            bool paired=v.landed && v.pair==r.symbol && (!fresh || at<6);
            reel(r,x,reelY,reelW,reelH,pitch,stage*(triple ? .245f+.03f*flash : paired ? .25f+.02f*std::sin(time*7) : .24f),
                 kept || paired ? Paint{1,.8f,.3f,1} : Paint{.74f,.7f,.86f,1});
        }
        shade(x,reelY,reelW,reelH);
        float holdY=by+stage*.29f;
        if (spinning && (v.choosing || kept)) {
            float beat=v.choosing ? 1+.04f*std::sin(time*9) : 1;
            p.box(x,holdY,reelW*beat,stage*.095f*beat,stage*.03f,kept ? Paint{1,.72f,.1f,1} : Paint{1,1,1,.13f});
            p.text(kept ? "HELD" : "HOLD",x,holdY,stage*.062f,0,kept ? ink : cream);
        }
    }
    p.line(bx-stage*.485f,reelY,bx-stage*.455f,reelY,stage*.02f,{1,.3f,.2f,1});
    p.line(bx+stage*.485f,reelY,bx+stage*.455f,reelY,stage*.02f,{1,.3f,.2f,1});
    if (!spinning) {
        float y=by+stage*.29f;
        bool paired=v.pair>=0 && fresh && at<4;
        constexpr const char* hints[]={"3 equal = party game","2 equal pay a little","? = quick game"};
        bool soon=v.phase==Phase::Show || v.phase==Phase::Ready;
        const char* text=v.phase==Phase::Ready ? "QUICK GAME!" : soon ? "GAME TIME!" : v.wild ? "Carmelo counts as anything" : hints[int(v.time/4)%3];
        if (paired) p.bold("A PAIR!  +"+Slot::credits(v.reelWin),bx,y,stage*.075f,0,yellow,stage*.9f,pop(at-.15f));
        else p.text(text,bx,y,stage*(soon ? .075f : .06f),0,soon ? yellow : muted,stage*.9f);
    } else if (v.choosing) {
        float part=float((Slot::holdUntil-v.elapsed)/(Slot::holdUntil-Slot::holdFrom));
        p.box(bx-stage*.45f*(1-part),by+stage*.365f,stage*.9f*part,stage*.018f,stage*.01f,{1,.72f,.1f,.9f});
    }
    for (int i=0; i<8; ++i) {
        constexpr Paint colors[]={{1,.84f,.1f,1},{1,.4f,.8f,1},{.4f,.88f,1,1},{.5f,1,.4f,1}};
        float phase=time/(spinning ? .5f : 1.6f)-i*.125f;
        float glow=std::max(0.f,1-std::abs(2*(phase-std::floor(phase))-1)*1.7f);
        auto c=colors[i%4];
        float x=bx+(i-3.5f)*stage*.1f, y=by+stage*.43f, size=stage*(.022f+.01f*glow);
        p.glow(x,y,size*.5f,size*.5f,size,fade(c,.6f*glow));
        p.box(x,y,size,size,size/2,fade(c,.35f+.65f*glow));
    }
    if (v.played) drawCell(v.light,true);

    // Credit and Carmelo on the left, the bet on the right. Above and below the board when upright.
    float unit=tall ? std::min(H*.75f,W) : H, column=(W-side)/2;
    float left=tall ? W*.05f : column/2, right=tall ? W*.95f : W-left;
    int from=tall ? -1 : 0, to=tall ? 1 : 0;
    float room=tall ? W*.43f : column*.86f, y=tall ? H*.035f : H*.1f;
    p.text(v.personal && !v.player.empty() ? v.player : "CREDIT",left,y,unit*.034f,from,muted,room);
    p.text(Slot::credits(v.credit),left,y+unit*.075f,unit*.072f,from,gold,room);
    int picked[2], n=0;
    for (int i=0; i<Slot::fruits && n<2; ++i) if (v.picks>>i&1) picked[n++]=Slot::Lemon+i;
    float slot=std::min(unit*(tall ? .1f : .14f),room*.42f), gap=slot*1.12f;
    p.text("YOUR FRUITS",right,y,unit*.034f,to,muted,room);
    float fx=tall ? right-slot/2-gap : right-gap/2, fy=y+unit*(tall ? .085f : .115f);
    for (int i=0; i<2; ++i) {
        p.box(fx+i*gap,fy,slot,slot,slot*.18f,i<n ? Paint{1,.68f,.4f,.9f} : Paint{1,1,1,.16f});
        p.box(fx+i*gap,fy,slot-4,slot-4,slot*.17f,i<n ? Paint{.25f,.16f,.1f,1} : Paint{.1f,.08f,.08f,1});
        if (i<n) p.art(picked[i],fx+i*gap,fy,slot*.85f);
    }
    auto bet=v.cost ? Slot::credits(v.cost) : "–";
    if (tall) p.text("Bet "+bet,right,y+unit*.17f,unit*.045f,to,gold,room);
    else {
        p.text("BET",right,y+unit*.28f,unit*.034f,to,muted,room);
        p.text(bet,right,y+unit*.355f,unit*.072f,to,gold,room);
    }
    // The egg collection. New eggs roll over from the board.
    bool full=v.phase==Phase::Show && v.party==Party::Basket;
    float nestSize=tall ? H*.12f : std::min(H*.21f,column*.75f), ex=tall ? W*.84f : right, ey=tall ? H*.9f : H*.795f;
    bool quick=v.mini!=Mini::None;
    // Once, before anything else begins
    bool rolls=quick ? v.phase==Phase::Ready : v.party==Party::None || v.party==Party::Basket ? fresh && v.party==Party::None : v.phase==Phase::Show;
    float trip=rolls ? at/.95f : 1;
    int landed=v.eggs-(trip<1 ? v.added : 0);
    if (full) p.glow(ex,ey-nestSize*.3f,nestSize*.6f,nestSize*.5f,nestSize*.5f,{1,.85f,.3f,.55f+.25f*std::sin(time*8)});
    basket(ex+(full ? nestSize*.03f*std::sin(time*30) : 0),ey,nestSize,std::max(0,landed));
    p.text(std::to_string(std::max(0,landed))+" / "+std::to_string(Slot::basketSize)+" eggs",ex,ey+nestSize*.62f,unit*.034f,0,full ? yellow : cream,room);

    if (v.played && trip>.1f && trip<1) {
        float lx,ly;
        place(v.light,lx,ly);
        for (int i=0; i<v.added; ++i) {
            float t=smooth((trip-.1f-.08f*i)/.72f);
            if (t<=0) continue;
            p.art(eggPicture(landed+i),lx+(ex-lx)*t,ly+(ey-nestSize*.4f-ly)*t-std::sin(t*pi)*H*.16f,nestSize*(.55f-.33f*t),t*9);
        }
    }
    // Carmelo watches, and has opinions.
    float big=tall ? H*.165f : std::min(H*.46f,column*1.02f);
    float cx=tall ? W*.17f : column*.5f, floor=tall ? H*.985f : H*.9f;
    const char* words=remark(v);
    int pose=Normal;
    float hop=.012f*std::sin(time*2.8f), rock=.03f*std::sin(time*2.8f);
    bool panic=v.phase==Phase::Show || (v.phase==Phase::Fox && v.shooed<0) || (fresh && at<6 && v.landing==Slot::Rotten);
    if (spinning) {
        hop=.05f*std::abs(std::sin(time*7));
        rock=.08f*std::sin(time*7);
        if (v.elapsed>Slot::holdFrom) pose=Squawk;
        else if (v.surprise==Surprise::Disco) pose=Disco;
        if (v.surprise==Surprise::Ufo) {                    // They take him along, and bring him back
            float t=float(v.elapsed);
            float up=smooth((t-1.2f)/.9f)*(1-smooth((t-2.8f)/.35f));
            if (up>0) { hop=up*.75f; rock=.5f*std::sin(time*6)*up; pose=Squawk; }
        }
    } else if (panic) {
        pose=Squawk;
        rock=.07f*std::sin(time*31);
    } else if (win && since<5) {
        pose=Proud;
        hop=.13f*std::abs(std::sin(since*6))*(1-since/5);
        cx+=std::sin(since*3)*big*.09f;                     // A moonwalk, more or less
    } else if (v.phase==Phase::Idle && v.at>20 && std::fmod(v.time,40.)>28 && !v.naked) {
        pose=Spa;
        rock=0;
        if (!words) words="Wake me\nif you win.";
    } else if (words && std::fmod(v.time,1.1)<.35) pose=Squawk;
    if (v.naked) pose=Naked;
    Paint skin=v.tanned ? Paint{.72f,.47f,.27f,1} : Paint{};
    p.glow(cx,floor-big*.04f,big*.35f,big*.01f,big*.12f,{0,0,0,.55f});
    p.art(pose,cx,floor-big*(.43f+hop),big,rock,skin);
    float speak=fresh ? at : v.phase==Phase::Spin ? float(v.elapsed>Slot::holdFrom+.1 ? v.elapsed-Slot::holdFrom-.1 : v.elapsed-.2) : v.phase==Phase::Idle ? float(std::fmod(v.time,11.)) : at;
    if (tall) bubble(words,cx+big*.6f,floor-big*.28f,unit*.036f,1,speak);
    else bubble(words,cx+big*.12f,floor-big*.97f,std::min(H*.037f,column*.095f),0,speak);

    if (spinning && v.surprise!=Surprise::None) {
        nonsense(bx,stage,cx,floor,big);
        if (v.surprise==Surprise::Blackout) drawCell(v.light,true);
    } else if (v.phase==Phase::Idle && v.at>8 && !tall) {
        // While nobody plays, a chick or two have somewhere to be.
        float t=std::fmod(time,23.f)-9;
        for (int i=0; i<3; ++i) if (float x=W*(-.1f+.11f*(t-i*.6f)); t>0 && x>-H*.1f && x<W+H*.1f)
            p.art(Chick,x,H*(.965f-.018f*std::abs(std::sin(time*8+i))),H*.075f,.12f*std::sin(time*8+i));
    }

    Paint tone=win || (fresh && v.payout && at<6) || v.choosing ? yellow : cream;
    if (tall) p.text(v.message,W/2,by+side/2+H*.035f,unit*.055f,0,tone,W*.92f);
    else p.text(v.message,W/2,H*.93f,H*.06f,0,tone,std::max(side,W-2*column*.9f));

    if (v.phase==Phase::Fox) {
        // He tiptoes along the bottom towards Carmelo.
        float way=float(std::min(1.,(v.shooed>=0 ? v.at-v.shooed : v.at)/Slot::foxSeconds));
        float x=W*1.05f+(cx+big*.75f-W*1.05f)*way, size=H*.24f, y0=H*.8f;
        if (v.shooed>=0) x+=float(v.shooed)*W*1.1f;
        y0-=H*.03f*std::abs(std::sin(at*(v.shooed>=0 ? 22 : 9)));
        p.glow(x,y0,size*.5f,size*.5f,size*.4f,{.1f,.02f,0,.6f});
        p.art(Slot::Fox,x,y0,size,(v.shooed>=0 ? .3f : -.1f)+.08f*std::sin(at*9));
        if (v.shooed<0) {
            float beat=1+.06f*std::sin(at*14);
            p.glow(bx,by,side*.5f,side*.12f,side*.15f,{.1f,0,.02f,.8f});
            p.bold("SHOO!",bx,by,side*.2f,0,{1,.45f,.2f,1},W*.9f,beat);
        } else p.text("half your bet back",bx,H*.985f-unit*.02f,unit*.03f,0,muted);
    }
    if (win) confetti(since,v.payout>=5*std::max(1,v.cost) ? 110 : 60,false);
    else if (fresh && v.pair>=0 && at<1.6f) for (int i=0; i<9; ++i) {
        // Chicken feed
        float a=-pi*(.15f+.7f*scatter(i,31)), far=at*H*(.5f+.4f*scatter(i,32));
        p.art(Slot::Corn,bx+std::cos(a)*far,reelY+std::sin(a)*far+at*at*H*.75f,H*.05f,at*7+i,{1,1,1,std::min(1.f,(1.6f-at)*3)});
    }
    if (v.phase==Phase::Show) p.box(W/2,H/2,W+4,H+4,0,{.03f,.01f,.05f,smooth((at-1.1f)/.7f)});
    if (v.phase==Phase::Ready) p.box(W/2,H/2,W+4,H+4,0,{.1f,.03f,.16f,smooth((at-.75f)/.25f)});
}

void Renderer::SlotScene::intro() {
    bool egg=v.party==Party::Egg;
    bool herd=v.party==Party::Overrun, eggs=v.party==Party::Basket;
    Paint back=herd ? Paint{.5f,.06f,.42f,1} : eggs ? Paint{.05f,.38f,.36f,1} : v.party==Party::Fry ? Paint{.5f,.07f,.04f,1} : egg ? Paint{.42f,.25f,.02f,1} : Paint{.07f,.2f,.45f,1};
    p.slope(0,H,blend(back,{0,0,0,1},.55f),back);
    rays(W/2,H*.5f,.35f,{1,.85f,.4f,.13f});
    const char* words[]={herd ? "CHICKEN" : eggs ? "EGG" : v.party==Party::Fry ? "FRY!" : egg ? "LAY" : "THROW!",herd ? "— AAAH! —" : eggs ? "— OH NO! —" : "THE!",herd ? "OVERRUN!" : eggs ? "PANIC!" : egg ? "GOLDEN EGG!" : "CHICKEN!"};
    float shake=0;
    for (int i=0; i<3; ++i) if (float t=at-.35f-.55f*i; t>.1f) shake=std::max(shake,.012f*std::exp(-t*9));
    float dx=shake*H*std::sin(time*90), dy=shake*H*std::cos(time*77);
    // He knows what is coming.
    float size=H*.48f;
    p.art(herd ? Slot::Hen : eggs ? int(Basket) : v.party==Party::Fry ? int(Slot::Pan) : egg ? int(Nest) : int(Slot::Sling),W*.84f+dx,H*.78f,size*.7f,.1f*std::sin(time*5));
    p.art(egg ? Pushing : Squawk,W*.15f+dx+H*.008f*std::sin(time*47),H*.76f+dy,size,.05f*std::sin(time*37));
    if (at>1.75f) bubble(herd ? "Those are\nmy cousins!" : eggs ? "I just mopped\nthe floor!" : egg ? "I need\na moment." : v.party==Party::Fry ? "I’m a vegetarian!" : "I’m a\nground bird!",W*.18f,H*.52f,H*.04f,0,at-1.75f);
    for (int i=0; i<3; ++i) if (float t=at-.35f-.55f*i; t>0)
        p.bold(words[i],W/2+dx,H*(.17f+.2f*i)+dy,H*(i==1 ? .13f : .19f),0,i==1 ? cream : yellow,W*.95f,slam(t));
    if (at>Slot::introSeconds-.25) p.box(W/2,H/2,W+4,H+4,0,{1,.95f,.8f,smooth((at-float(Slot::introSeconds)+.25f)/.25f)});
}

void Renderer::SlotScene::fry(bool overFire) {
    bool done=v.phase==Phase::Prize;
    float m=float(v.multiplier), heat=std::log(std::max(1.f,m))/3, cx=W/2, panY=H*.7f;
    if (!overFire) {
        // The fire is out. A drawn one has to do.
        backdrop({.42f,.3f,.26f,1});
        for (int i=0; i<16; ++i) {
            float lean=scatter(i,1)-.5f, flicker=.75f+.25f*std::sin(time*(6+5*scatter(i,2))+i*2);
            float tall=H*(.16f+.16f*heat)*(1-1.3f*std::abs(lean))*flicker;
            p.glow(cx+lean*H*.75f,H*.93f-tall*.55f,H*.015f,tall*.8f,H*.06f,{1,.33f+.3f*scatter(i,3),.05f,.5f});
        }
        p.glow(cx,H*.95f,H*.5f,H*.02f,H*.15f,{1,.72f,.2f,.7f});
    }
    p.use(pictures);
    if (W>=1.34f*H) p.slope(0,H*.45f,{.03f,.01f,.03f,.75f},{.03f,.01f,.03f,0});
    // More smoke the longer he stays.
    int clouds=done && v.burned ? 26 : int(18*heat)+(v.smoking ? 16 : 0);
    for (int i=0; i<clouds; ++i) {
        float t=time*(.22f+.1f*scatter(i,4))+scatter(i,5);
        t-=std::floor(t);
        float dark=(done && v.burned) || v.smoking ? .06f : .35f-.2f*heat;
        p.glow(cx+(scatter(i,6)-.5f)*H*.5f+std::sin(t*5+i)*H*.03f,panY-H*.08f-t*H*.6f,H*.02f,H*.02f,H*(.05f+.12f*t),
               {dark,dark,dark,.4f*std::min(1.f,t*6)*(1-t)});
    }
    Paint pale{}, brown{1,.74f,.4f,1}, crisp{.6f,.33f,.18f,1}, coal{.3f,.17f,.13f,1};
    Paint skin=heat<.4f ? blend(pale,brown,heat/.4f) : heat<.75f ? blend(brown,crisp,(heat-.4f)/.35f) : blend(crisp,coal,(heat-.75f)/.25f);
    float shake=done ? 0 : H*.012f*heat*std::sin(time*43), size=H*.5f;
    const char* words;
    p.line(cx+H*.26f,panY-H*.005f,cx+H*.62f,panY-H*.06f,H*.034f,{.1f,.08f,.09f,1});
    p.line(cx+H*.42f,panY-H*.03f,cx+H*.61f,panY-H*.06f,H*.042f,{.32f,.14f,.07f,1});
    if (done && v.burned) {
        p.art(Burnt,cx,panY-size*.32f,size*.88f,.02f*std::sin(time*3));
        float t=std::min(1.f,(at-1)/3);                     // One last feather
        if (t>0) p.art(Slot::Feather,cx+H*(.2f+.09f*std::sin(t*13)),H*.2f+t*H*.62f,H*.09f,std::sin(t*13)*.7f,{.3f,.25f,.25f,1});
        words=at<1.6f ? nullptr : "Well done.\nVery well done.";
    } else if (done) {
        float up=smooth(at*2.5f);
        p.art(Proud,cx,panY-size*(.3f+.08f*up)-H*.03f*std::abs(std::sin(at*6)),size*.84f,.08f*std::sin(at*9),skin);
        words="I saw a light.\nIt was yellow.";
    } else {
        p.art(heat>.7f ? int(Squawk) : int(Spa),cx+shake,panY-size*(heat>.7f ? .4f : .31f),size,heat>.7f ? .06f*std::sin(time*37) : 0,skin);
        words=v.smoking ? nullptr : m<1.5f ? "Ahh. The spa." : m<2.7f ? "Warmer than\nin the brochure." : m<4.5f ? "Is that smell…\nme?" :
              m<8 ? "I’m medium!\nMEDIUM!" : "GET ME OUT!!!";
    }
    // The front of the pan hides his feathers.
    p.box(cx,panY+H*.035f,H*.56f,H*.1f,H*.045f,{.09f,.07f,.085f,1});
    p.box(cx,panY-H*.006f,H*.6f,H*.026f,H*.013f,{.3f,.27f,.31f,1});
    p.glow(cx,panY+H*.085f,H*.42f,H*.004f,H*.05f,{1,.4f,.08f,.35f+.45f*heat});
    if (done && v.burned && at<1.1f) {
        p.box(W/2,H/2,W+4,H+4,0,{.02f,.015f,.02f,at<.12f ? 0 : 1-smooth((at-.12f)/1)});
        if (at<.12f) p.box(W/2,H/2,W+4,H+4,0,{1,.6f,.2f,.85f});
    }
    if (done) bubble(words,cx+size*.42f,panY-size*.36f,H*.04f,1,at-.7f);
    else {
        bubble(words,cx+size*.24f,panY-size*(heat>.7f ? .92f : .59f),H*.04f,1);
        float beat=1+.05f*heat*std::sin(time*(5+14*heat));
        p.digits(Slot::credits(v.base*int(m*10+1e-4f)/10),W/2,H*.16f,H*.2f*(heat>.3f ? beat : 1),blend(yellow,{1,.25f,.12f,1},heat*1.1f));
    }
    if (v.smoking && !done) {
        float beat=1+.07f*std::sin(time*15);
        p.bold("OUT!",W/2-std::min(W*.34f,H*.56f),H*.42f,H*.15f,0,{1,.3f,.15f,1},W*.3f,beat);
        p.bold("OUT!",W/2+std::min(W*.34f,H*.56f),H*.42f,H*.15f,0,{1,.3f,.15f,1},W*.3f,beat);
    }
    banner(H*.93f,done ? cream : v.smoking ? Paint{1,.45f,.25f,1} : yellow);
    if (done && !v.burned) confetti(at,v.tenths>=40 ? 110 : 40,false);
    if (done) prize(H*.2f);
}

void Renderer::SlotScene::toss() {
    // Metres from the slingshot become pixels. After the landing the picture moves closer.
    bool flying=v.phase==Phase::Flight, done=v.phase==Phase::Prize;
    int now=done ? 1 : v.attempt;
    float scale=W*.8f/118, x0=W*.155f, ground=H*.79f;
    float air=float(Slot::airSeconds), t=done ? 1 : flying ? std::min(1.f,at/air) : 0;
    float landed=done ? at+float(Slot::flightSeconds)-air : flying ? at-air : -1;
    int zone=v.zone[size_t(now)];
    float distance=float(v.distance[size_t(now)]), shown=std::min(distance,126.f);
    float zoom=1, focusX=0, focusY=0;
    if (landed>0 && zone!=Slot::Beyond && zone>=0) {
        zoom=1+.9f*smooth(landed/.45f);
        focusX=x0+shown*scale;
        focusY=ground-H*.1f;
    }
    float glide=(zoom-1)/.9f;
    auto X=[&](float d) { float x=x0+d*scale; return (x-focusX)*zoom+focusX+(W*.5f-focusX)*glide; };
    auto Y=[&](float y) { return (y-focusY)*zoom+focusY+(H*.55f-focusY)*glide; };
    float z=zoom*H;

    p.use(pictures);
    p.slope(0,H*.5f,{.17f,.2f,.45f,1},{.86f,.5f,.5f,1});
    p.slope(H*.5f,H,{.86f,.5f,.5f,1},{1,.78f,.48f,1});
    p.glow(W*.72f,H*.5f,H*.1f,H*.1f,H*.3f,{1,.86f,.5f,.55f});
    p.box(W*.72f,H*.5f,H*.15f,H*.15f,H*.075f,{1,.93f,.68f,1});
    for (int i=0; i<5; ++i) {
        float x=std::fmod(scatter(i,1)*W*1.4f+time*(4+v.wind)*W*.0015f*(1+scatter(i,2)),W*1.4f), y=H*(.1f+.26f*scatter(i,3));
        if (x<0) x+=W*1.4f;
        x-=W*.2f;
        p.box(x,y,H*.24f,H*.045f,H*.03f,{1,.93f,.9f,.4f});
        p.box(x+H*.02f,y-H*.025f,H*.13f,H*.05f,H*.03f,{1,.93f,.9f,.4f});
    }
    for (int i=0; i<6; ++i)
        p.box((i*.22f-.03f)*W-(X(0)-x0)*-.12f,Y(ground)+H*.02f,W*.42f,H*(.24f+.16f*scatter(i,8)),H*.2f,{.36f+.04f*(i%2),.4f+.05f*(i%2),.36f,1});
    p.slope(Y(ground),H+2,{.42f,.62f,.27f,1},{.2f,.36f,.16f,1});

    // Every zone has its color, its prize and its building.
    constexpr Paint colors[]={{.45f,.7f,.95f,1},{.95f,.8f,.35f,1},{.6f,.4f,.22f,1},{.9f,.45f,.3f,1},
                              {.35f,.85f,.45f,1},{.85f,.2f,.25f,1},{1,.82f,.15f,1}};
    float from=0;
    for (int i=0; i<7; ++i) {
        float until=float(Slot::zones[i].until), x=X((from+until)/2), w=(until-from)*scale*zoom;
        bool hit=landed>0 && zone==i;
        p.box(x,Y(ground)+z*.022f,w-3,z*.024f,z*.008f,fade(colors[i],hit ? 1 : .8f));
        p.bold(Slot::grouped(v.base*Slot::zones[i].tenths/10),x,Y(ground)+z*.062f,H*.034f*(zoom>1.4f ? 1.6f : 1),0,hit ? yellow : cream);
        from=until;
    }
    auto stand=[&](int picture,float metres,float size,float bottom=1) {
        p.art(picture,X(metres),Y(ground)-z*size*(bottom-.5f)+z*.012f,z*size);
    };
    p.box(X(15),Y(ground)+z*.004f,z*.24f,z*.022f,z*.011f,{.35f,.6f,.9f,1});
    p.box(X(14.4f),Y(ground)+z*.001f,z*.13f,z*.007f,z*.004f,{.8f,.92f,1,.8f});
    stand(Hay,40,.21f,.97f);
    stand(Dung,59,.2f,.94f);
    stand(Scarecrow,74,.25f);
    stand(House,93,.15f,.97f);
    stand(Henhouse,85,.19f,.97f);
    stand(Church,100,.34f,.98f);

    // The slingshot, and how far it is pulled.
    float angle=v.angle*pi/180, ax=X(0), ay=Y(ground-H*.185f), slingSize=z*.25f;
    float pull=t>0 ? 0 : z*(.035f+.17f*v.power/100), px=ax-std::cos(angle)*pull, py=ay+std::sin(angle)*pull;
    float fork=slingSize*.133f, twang=t>0 && t<.3f ? std::sin(t*110)*z*.02f*(1-t/.3f) : 0;
    p.line(ax+fork,ay,t>0 ? ax+twang : px,t>0 ? ay+std::abs(twang) : py,z*.012f,{.5f,.1f,.08f,1});
    p.art(Slot::Sling,ax,ay+slingSize*.29f,slingSize);
    if (v.phase==Phase::Aim) {
        // Only the beginning of the path. The wind is up to the player.
        float power=v.power/100.f, range=130*power*power*std::sin(2*angle);
        for (int i=1; i<=9; ++i) {
            float d=range*.05f*i, h=d*std::tan(angle)*(1-d/std::max(1.f,range));
            p.box(ax+d*scale,ay-h*scale,H*.013f,H*.013f,H*.007f,{1,1,1,.95f-.09f*i});
        }
    }
    float size=z*.17f, x=px, y=py, spin=-angle+.2f;
    int pose=Flying;
    Paint skin{};
    if (t>0) {
        // A parabola. Very steep shots stay inside the picture.
        float d=shown*t, h=shown*std::tan(angle)*t*(1-t)*scale, limit=ground-H*.2f;
        h=limit*(1-std::exp(-h/limit));
        x=X(d);
        y=Y(ground-H*.185f*(1-t)-h);
        float ahead=std::tan(angle)*(1-2*t);
        spin=t<1 ? -std::atan(ahead*.8f)-.2f+.15f*std::sin(time*25) : 0;
        for (int i=1; i<8 && t<1; ++i) {                    // Feathers mark the way
            float back=t-i*.035f;
            if (back<=0) break;
            float hb=shown*std::tan(angle)*back*(1-back)*scale;
            hb=limit*(1-std::exp(-hb/limit));
            p.art(Slot::Feather,X(shown*back),Y(ground-H*.185f*(1-back)-hb)+i*i*z*.0015f,z*.035f,i*1.7f+time*3,{1,.95f,.75f,.8f-.09f*i});
        }
    }
    const char* words=nullptr;
    bool visible=true;
    if (landed>=0 && zone>=0) {
        float drop=std::exp(-landed*7)*std::abs(std::cos(landed*18));
        constexpr const char* lines[]={"Refreshing.","Five stars.","Why is it\nwarm?","He gets me.","Ladies.","MY SOUP!",
                                       "I can see\nmy house!","Tell my eggs\nI love them!"};
        words=landed>.55f ? lines[zone] : nullptr;
        size=z*.17f;
        spin=.05f*std::sin(time*5);
        float base=Y(ground);
        switch (zone) {
        case Slot::Puddle: pose=Squawk; y=base-size*.26f; skin={.75f,.88f,1,1}; break;
        case Slot::Hay: pose=Proud; y=base-z*(.1f+.05f*drop)-size*.35f; break;
        case Slot::Dung: pose=Squawk; y=base-z*.045f-size*.3f; skin={.72f,.55f,.4f,1}; break;
        case Slot::Scarecrow: pose=Proud; x=X(74)+z*.035f; y=base-z*(.06f+.04f*drop)-size*.4f; break;
        case Slot::Henhouse: pose=Proud; x=X(85); y=base-z*(.145f+.05f*drop)-size*.4f; break;
        case Slot::Window: visible=false; x=X(93); y=base-z*.1f; break;
        case Slot::Church: pose=Proud; x=X(100); y=base-z*(.325f+.04f*drop)-size*.42f; break;
        default: {
            // He waves from very far away, and comes back by parachute.
            float down=smooth((landed-.5f)/3);
            x=W*(.95f-.2f*down);
            y=H*(-.15f+.75f*down);
            spin=.12f*std::sin(time*3);
            p.art(Parachute,x-H*.01f,y-H*.15f,H*.24f,spin);
            pose=Squawk;
            size=H*.17f;
        }
        }
        for (int i=0; i<16 && landed<1 && zone!=Slot::Beyond; ++i) { // Splashes, straw, glass or worse
            float a=-pi*(.1f+.8f*scatter(i,2)), far=landed*z*(.15f+.3f*scatter(i,3));
            float sx=X(shown)+std::cos(a)*far, sy=base-z*.03f+std::sin(a)*far+landed*landed*z*.4f;
            if (zone==Slot::Henhouse || zone==Slot::Scarecrow || zone==Slot::Church) p.art(Slot::Feather,sx,sy,z*.03f,landed*9+i,{1,1,1,1-landed});
            else p.box(sx,sy,z*.012f,z*.012f,zone==Slot::Window ? 0 : z*.006f,fade(zone==Slot::Window ? Paint{.7f,.92f,1,1} : colors[zone],1-landed),landed*8+i);
        }
        if (zone==Slot::Henhouse) for (int i=0; i<4; ++i)   // The hens applaud
            p.art(Slot::Carmelo,X(85)+(i-1.5f)*z*.07f,base-z*(.035f+.025f*std::abs(std::sin(time*8+i))),z*.075f,0,{1,.93f,.85f,1});
    }
    if (now==1 && v.zone[0]>=0 && v.distance[0]<120)
        p.art(Slot::Feather,X(float(v.distance[0])),Y(ground)-z*.03f,z*.05f,.4f);
    if (visible) p.art(pose,x,y,size,spin,skin);
    if (t<=0) p.line(ax-fork,ay,px,py,z*.014f,{.88f,.29f,.23f,1});
    if (visible || words) bubble(v.phase==Phase::Aim ? (v.attempt ? "AGAIN?!" : at<4 ? "Is this thing\ninsured?" : "A little more\nto the left…") : words,
        x+size*.1f,std::max(H*.24f,y-size*.45f),H*.034f,v.phase==Phase::Aim ? 1 : 0,v.phase==Phase::Aim ? at-.3f : landed-.55f);

    if (!done) {
        p.bold("THROW "+std::to_string(now+1)+" OF 2",W*.03f,H*.06f,H*.05f,-1,cream);
        if (now==1) p.bold("First: "+Slot::credits(v.base*Slot::zones[v.zone[0]].tenths/10),W*.03f,H*.12f,H*.036f,-1,yellow);
        // The wind sock: a longer arrow for more wind.
        float wx=W*.86f, wy=H*.115f, reach=v.wind*H*.008f, head=v.wind<0 ? -1.f : 1.f;
        p.bold(v.wind ? "WIND  "+std::string(v.wind>0 ? "+" : "−")+std::to_string(std::abs(v.wind))+" m" : "NO WIND",wx,H*.055f,H*.042f,0,cream);
        if (v.wind) {
            p.line(wx-reach,wy,wx+reach,wy,H*.012f,{1,.5f,.25f,1});
            for (int s:{-1,1}) p.line(wx+reach,wy,wx+reach-head*H*.025f,wy+s*H*.02f,H*.012f,{1,.5f,.25f,1});
        }
    }
    if (v.phase==Phase::Aim) {
        p.bold(std::to_string(v.power)+"%  ·  "+std::to_string(v.angle)+"°",W/2,H*.07f,H*.06f,0,yellow);
        float left=float(std::clamp(v.left/Slot::aimSeconds,0.,1.));
        p.box(W/2,H*.125f,H*.4f*left,H*.012f,H*.006f,{1,1,1,.7f});
    }
    if (done) {
        confetti(at,v.tenths>=15 ? 90 : 0,false);
        prize(H*.2f);
    }
    banner(H*.945f,done || landed>0 ? yellow : cream,.045f);
}

void Renderer::SlotScene::nest() {
    bool pushing=v.phase==Phase::Push, hatching=v.phase==Phase::Hatch, done=v.phase==Phase::Prize || v.phase==Phase::Emperor;
    bool golden=done && v.laid==Laid::Golden;
    float cx=W/2, floor=H*.86f, pressure=float(v.pressure);
    p.use(pictures);
    // Red velvet and a spotlight
    p.slope(0,H,{.2f,.02f,.05f,1},{.42f,.05f,.09f,1});
    for (int i=0; i<14; ++i) p.glow((i+.5f)*W/14,H*.4f,W*.004f,H*.9f,W*.03f,{.1f,0,.02f,.55f});
    p.slope(H*.8f,H,{.33f,.17f,.08f,1},{.16f,.07f,.04f,1});
    if (golden) rays(cx,H*.55f,.4f,{1,.86f,.3f,.2f});
    p.glow(cx,H*.55f,H*.25f,H*.35f,H*.35f,{1,.86f,.55f,golden ? .75f : .33f});
    p.glow(cx,floor,H*.4f,H*.01f,H*.1f,{0,0,0,.5f});

    float nestSize=H*.46f, nestY=floor-nestSize*.4f, size=H*.52f;
    float strain=hatching ? std::min(1.f,at/1.6f) : std::clamp(pressure,0.f,1.1f);
    float shake=H*.011f*strain*std::sin(time*(26+22*strain));
    bool out=done || (hatching && at>2.05f);
    p.art(Nest,cx,nestY,nestSize);
    if (!out) {
        // He swells a little with every push.
        float swell=1+.12f*strain;
        bool bare=v.naked && v.popped>=0;
        p.cut(bare ? Naked : Pushing,cx+shake,nestY-size*.36f,size*swell,size*(2-swell),.02f*std::sin(time*21)*strain);
        if (v.popped>=0 && v.popped<2 && pushing) for (int i=0; i<26; ++i) {
            float t=float(v.popped)/2, a=2*pi*scatter(i,1), far=H*(.1f+.5f*scatter(i,2))*(1-std::exp(-t*5));
            p.art(Slot::Feather,cx+std::cos(a)*far,nestY-size*.3f+std::sin(a)*far*.6f+t*t*H*.5f,H*.07f,t*8+i,{1,.93f,.5f,1-t*.8f});
        }
        const char* words=hatching ? "Hnnn… bo-bo-bo…" : v.popped>=0 && v.popped<1.6 ? "MY FEATHERS!!" :
            pressure>Slot::greenHigh ? "Too much!\nTOO MUCH!" : pressure>Slot::greenLow ? "Hnnnngggg…" : at<1.5f ? "Everybody!\nWith me!" : "I can’t feel\nanything.";
        bubble(words,cx+size*.2f,nestY-size*.86f,H*.04f,1);
    } else {
        float away=smooth((done ? 1 : at-2.05f)*2.5f), eggY=nestY-nestSize*.13f;
        int pose=done ? (v.laid==Laid::Fried ? Squawk : Proud) : Squawk;
        float hop=done && v.laid!=Laid::Fried ? .1f*std::abs(std::sin(at*5)) : 0;
        p.art(v.naked ? Naked : pose,cx-H*.36f*away,floor-size*(.42f+hop),size,.05f*std::sin(time*6));
        constexpr int eggs[]={FriedEgg,BoiledEgg,EasterEgg,GoldenEgg};
        if (done) {
            float grow=pop(at)*(golden ? 1.25f : 1);
            if (golden) p.glow(cx,eggY-H*.05f,H*.1f,H*.1f,H*.25f,{1,.85f,.3f,.8f});
            p.art(eggs[int(v.laid)],cx,eggY-H*(golden ? .06f : .02f),H*.29f*grow,.06f*std::sin(time*4));
            constexpr const char* lines[]={"It’s…\navant-garde.","Four minutes.\nPerfect.","It’s already\npainted?!","I AM A GOD\nAMONG HENS!"};
            bubble(lines[int(v.laid)],cx-H*.55f,floor-size*.55f,H*.042f,-1,at-.9f);
        } else p.art(Slot::Egg,cx,eggY,H*.24f*pop(at-2.05f),.22f*std::sin(at*17));
    }
    if (hatching) {
        // Lights out, and silence
        float dark=.62f*smooth((at-1.5f)/.5f);
        p.box(W/2,H/2,W+4,H+4,0,{.02f,0,.03f,dark});
        if (at>2.05f) {
            p.glow(cx,nestY-nestSize*.1f,H*.1f,H*.1f,H*.22f,{1,.9f,.6f,.35f});
            p.art(Slot::Egg,cx,nestY-nestSize*.13f,H*.24f*pop(at-2.05f),.22f*std::sin(at*17));
        }
    }
    if (pushing) {
        // The gauge, with everything below the red zone allowed.
        float gx=cx+std::min(W*.36f,H*.55f), gy=H*.5f, gh=H*.56f, gw=H*.075f, bottom=gy+gh/2, most=1.1f;
        p.box(gx,gy,gw+H*.022f,gh+H*.022f,H*.03f,{.95f,.8f,.45f,1});
        p.box(gx,gy,gw,gh,H*.022f,{.09f,.05f,.08f,1});
        float low=float(Slot::greenLow)/most*gh, high=float(Slot::greenHigh)/most*gh;
        bool good=pressure>=Slot::greenLow && pressure<=Slot::greenHigh;
        p.box(gx,bottom-(low+high)/2,gw,high-low,0,{.2f,.85f,.35f,good ? 1 : .55f});
        p.box(gx,bottom-(gh+high)/2,gw,gh-high-H*.01f,0,{.9f,.15f,.12f,.6f});
        float fill=std::min(1.f,pressure/most)*gh;
        p.box(gx,bottom-fill/2,gw*.4f,fill,gw*.2f,{1,.95f,.85f,.95f});
        p.box(gx,bottom-fill,gw*1.5f,H*.014f,H*.007f,{1,1,1,1});
        if (good) p.glow(gx,bottom-(low+high)/2,gw,high-low,H*.05f,{.3f,1,.45f,.4f});
        // One egg for every second in the green zone.
        float filled=float(v.green)*8;
        for (int i=0; i<8; ++i) {
            float x=cx+(i-3.5f)*H*.085f, part=std::clamp(filled-i,0.f,1.f), s=H*.085f;
            p.art(Slot::Egg,x,H*.075f,s,0,{.35f,.25f,.3f,.8f});
            if (part>0) p.art(GoldenEgg,x,H*.075f,s*(part<1 ? .6f+.4f*part : 1),0,{1,1,1,part});
        }
        float rest=float(std::clamp((Slot::pushSeconds-v.at)/(Slot::pushSeconds-Slot::warmupSeconds),0.,1.));
        p.box(cx,H*.135f,H*.66f*rest,H*.012f,H*.006f,{1,1,1,.7f});
        float beat=1+.08f*std::abs(std::sin(time*9));
        p.bold("PUSH!",cx-std::min(W*.33f,H*.52f),H*.45f,H*.12f,0,yellow,W*.3f,beat);
    }
    if (done) {
        confetti(at,golden ? 260 : v.laid==Laid::Easter ? 90 : v.laid==Laid::Boiled ? 40 : 0,golden);
        if (!golden) prize(H*.2f);
    }
    banner(H*.945f,pushing ? cream : yellow,golden ? .06f : .047f);
}

void Renderer::SlotScene::reel(const Slot::Reel& r,float x,float y,float w,float h,float pitch,float size,Paint paper) {
    p.box(x,y,w,h,h*.045f,paper);
    float nudge=r.moving || r.still>1 ? 0 : .13f*std::exp(-float(r.still)*11)*std::sin(float(r.still)*42);
    float position=float(r.position)+nudge, part=position-std::floor(position);
    int whole=int(std::floor(position));
    for (int k=-1; k<=2; ++k)
        p.cut(Slot::strip[size_t(((whole+k)%20+20)%20)],x,y-(k-part)*pitch,k==0 ? size : size*.92f,k==0 ? size : size*.92f,0,{},y-h/2,y+h/2);
}
void Renderer::SlotScene::shade(float x,float y,float w,float h) {
    // Round the reel: darker towards the top and the bottom.
    for (int k=0; k<4; ++k) for (int end:{-1,1})
        p.box(x,y+end*(h/2-h*(.025f+.05f*k)),w,h*.05f,0,{.1f,.04f,.12f,.62f-.15f*k});
}

// The basket with everything collected so far, piled up above its rim.
void Renderer::SlotScene::basket(float x,float y,float size,int eggs) {
    constexpr int rows[]={8,8,7,6,5,4,2};
    float egg=size*.2f, rim=y-size*.12f;
    int left=eggs, n=0;
    for (int row=0; row<7 && left>0; ++row) {
        int here=std::min(left,rows[row]);
        left-=here;
        for (int i=0; i<here; ++i, ++n)
            p.art(eggPicture(n),x+(i-(rows[row]-1)*.5f)*size*.108f,rim+size*.02f-row*size*.095f,egg,.5f*(scatter(n,2)-.5f));
    }
    p.art(Basket,x,y,size);
}

void Renderer::SlotScene::wheel() {
    p.use(pictures);
    p.slope(0,H,{.2f,.02f,.17f,1},{.5f,.06f,.42f,1});
    bool stopped=v.spins>0;
    float since=at-float(Slot::wheelStop);
    rays(W/2,H*.5f,stopped ? 1.1f : .3f,{1,.85f,.4f,stopped ? .2f : .1f});

    constexpr int fields=Slot::wheelFields, parts=6;
    constexpr float field=2*pi/fields;
    constexpr Paint colors[]={{.93f,.25f,.2f,1},{1,.76f,.12f,1},{.55f,.22f,.95f,1},{.1f,.68f,.38f,1},{.98f,.5f,.12f,1},
                              {.12f,.5f,.92f,1},{.93f,.25f,.2f,1},{1,.76f,.12f,1},{.55f,.22f,.95f,1},{.1f,.68f,.38f,1}};
    float x=W/2, y=H*.535f, r=H*.31f;
    auto place=[&](double turn) { return float(-pi/2-(turn-v.wheel)*field); }; // The pointer is at the top
    // The stand, the rim and its lights
    for (int s:{-1,1}) p.line(x,y,x+s*H*.22f,H*.96f,H*.045f,{.3f,.14f,.08f,1});
    p.glow(x,y,r*1.6f,r*1.6f,r*.5f,{0,0,0,.35f});
    p.box(x,y,r*2.26f,r*2.26f,r*1.13f,{.42f,.19f,.06f,1});
    p.box(x,y,r*2.2f,r*2.2f,r*1.1f,{.85f,.55f,.13f,1});
    int now=((int(std::floor(v.wheel))%fields)+fields)%fields;
    for (int i=0; i<fields; ++i) {
        Paint c=colors[size_t(i)];
        if (stopped) c=i==now ? blend(c,{1,1,1,1},.35f+.35f*std::cos(since*12)) : blend(c,{.1f,.03f,.1f,1},.55f*smooth(since*3));
        for (int k=0; k<parts; ++k) {
            float a=place(i+k/float(parts)), b=place(i+(k+1)/float(parts));
            p.triangle(x,y,x+std::cos(a)*r,y+std::sin(a)*r,x+std::cos(b)*r,y+std::sin(b)*r,c);
        }
    }
    for (int i=0; i<fields*parts; ++i) {
        float a=place(i/float(parts)), b=place((i+1)/float(parts));
        p.line(x+std::cos(a)*r,y+std::sin(a)*r,x+std::cos(b)*r,y+std::sin(b)*r,H*.008f,{1,.93f,.7f,1});
    }
    for (int i=0; i<fields; ++i) {
        float a=place(i);
        p.line(x,y,x+std::cos(a)*r,y+std::sin(a)*r,H*.007f,{1,.93f,.7f,1});
        p.box(x+std::cos(a)*r,y+std::sin(a)*r,H*.022f,H*.022f,H*.011f,{1,.98f,.9f,1});
    }
    for (int i=0; i<20; ++i) {
        float a=i*pi/10;
        bool on=stopped ? std::fmod(since*5,2.f)<1 : (i+int(time*(v.wheelSpeed>0 ? 9 : 3)))%3==0;
        float bx=x+std::cos(a)*r*1.065f, by=y+std::sin(a)*r*1.065f;
        if (on) p.glow(bx,by,H*.008f,H*.008f,H*.022f,{1,.9f,.5f,.9f});
        p.box(bx,by,H*.018f,H*.018f,H*.009f,on ? Paint{1,1,.85f,1} : Paint{.5f,.27f,.08f,1});
    }
    for (int i=0; i<fields; ++i) {
        float a=place(i+.5), far=r*.76f;
        bool here=stopped && i==now;
        auto number=std::to_string(Slot::wheel[size_t(i)]);
        float zoom=here ? 1.2f+.1f*std::cos(since*12) : 1;
        for (auto [d,tone]:{std::pair{H*.004f,here ? Paint{1,1,1,1} : ink},{0.f,here ? ink : Paint{1,1,1,1}}}) {
            p.text(number,x+std::cos(a)*far+d,y+std::sin(a)*far+d,H*.075f,0,tone,1e6f,zoom,a+pi/2);
            if (number!="6" && number!="9") continue;       // They look the same upside down
            float low=far-H*.037f*zoom, w=H*.014f*zoom, mx=x+std::cos(a)*low+d, my=y+std::sin(a)*low+d;
            p.line(mx+std::sin(a)*w,my-std::cos(a)*w,mx-std::sin(a)*w,my+std::cos(a)*w,H*.007f,tone);
        }
    }
    // One of the cousins sits in the middle and turns with it.
    p.box(x,y,r*.56f,r*.56f,r*.28f,{.85f,.55f,.13f,1});
    p.box(x,y,r*.5f,r*.5f,r*.25f,{.98f,.93f,.8f,1});
    p.art(v.wheelSpeed>1 ? int(Crazy) : int(Slot::Hen),x,y,r*.46f,float(v.wheel)*field);
    // The pointer bends when a stud passes.
    float part=float(v.wheel-std::floor(v.wheel)), bend=v.wheelSpeed>0 ? -.38f*std::max(0.f,1-part*5)*std::min(1.f,float(v.wheelSpeed)) : 0;
    if (v.wheelSpeed>9) bend=-.22f+.1f*std::sin(time*70);
    float px=x, py=y-r*1.2f, tall=r*.3f, wide=r*.11f, c=std::cos(bend), s=std::sin(bend);
    auto turn=[&](float dx,float dy) { return std::pair{px+dx*c-dy*s,py+dx*s+dy*c}; };
    auto [lx,ly]=turn(-wide,0);
    auto [rx,ry]=turn(wide,0);
    auto [tx,ty]=turn(0,tall);
    for (auto [thick,tone]:{std::pair{H*.022f,ink},{H*.01f,Paint{1,.2f,.16f,1}}}) {
        p.triangle(lx,ly,rx,ry,tx,ty,tone);
        p.line(lx,ly,rx,ry,thick,tone);
        p.line(rx,ry,tx,ty,thick,tone);
        p.line(tx,ty,lx,ly,thick,tone);
    }
    p.box(px,py,r*.11f,r*.11f,r*.055f,{1,.93f,.7f,1});

    // Carmelo hopes for a small number, his family for a large one.
    float size=H*.36f, side=std::min(W*.36f,H*.62f), floor=H*.93f;
    bool many=v.spins>=8;
    float hop=stopped ? H*.03f*std::abs(std::sin(since*9)) : 0;
    p.art(stopped && !many ? int(Proud) : int(Squawk),x-side,floor-size*.42f-(many ? 0 : hop),size,(stopped && many ? .1f : .03f)*std::sin(time*(many ? 37 : 5)));
    for (int i=0; i<3; ++i) {
        float jump=H*.035f*std::abs(std::sin(time*(v.wheelSpeed>0 || many ? 8 : 4)+i*1.3f));
        p.cut(many ? int(Crazy) : int(Slot::Hen),x+side+(i-1)*H*.1f,floor-size*(i==1 ? .4f : .27f)-jump,-size*.62f,size*.62f,.06f*std::sin(time*7+i));
    }
    const char* words=stopped ? v.spins==12 ? "TWELVE?!\nI need a nap." : many ? "Who invited\nALL of them?!" : v.spins==3 ? "Three.\nThank you." : "I can live\nwith that." :
        at<Slot::wheelFrom ? "Please say\nthree." : v.wheelSpeed>3 ? "Three, three,\nthree…" : "Stop.\nSTOP. NOW!";
    float age=stopped ? since-.3f : at<Slot::wheelFrom ? at-.4f : v.wheelSpeed>3 ? at-float(Slot::wheelFrom)-.3f : 1;
    bubble(words,x-side+size*.06f,floor-size*.88f,H*.036f,0,age);
    if (stopped) {
        confetti(since,60,false);
        p.glow(x,y+H*.045f,H*.3f,H*.16f,H*.09f,{.05f,.01f,.08f,.85f*smooth(since*4)});
        if (since>.1f) {
            p.bold(std::to_string(v.spins),x,y,H*.21f,0,yellow,1e6f,slam(since-.1f));
            p.bold("FREE SPINS!",x,y+H*.13f,H*.075f,0,cream,1e6f,slam(since-.25f));
        }
    } else p.bold("FREE SPINS",x,H*.06f,H*.075f,0,cream,W*.9f);
    if (float left=float(Slot::wheelSeconds)-at; left<.25f) p.box(W/2,H/2,W+4,H+4,0,{1,.95f,.8f,smooth(1-left/.25f)});
    banner(H*.955f,yellow,.04f);
}

void Renderer::SlotScene::overrun() {
    float whole=float(Slot::overrunSeconds(v.spins)), t=at, wild=std::min(1.f,t/20);
    p.use(pictures);
    // The colors wander slowly. Everything else doesn't.
    auto hue=[&](float shift,float light) {
        float a=time*1.1f+shift;
        return Paint{light*(.55f+.45f*std::sin(a)),light*(.4f+.35f*std::sin(a+2.1f)),light*(.6f+.4f*std::sin(a+4.2f)),1};
    };
    p.slope(0,H,hue(0,.5f),hue(1.6f,.95f));
    rays(W/2,H*.4f,.5f,{1,.95f,.6f,.1f+.08f*wild});
    float shake=H*.006f*wild, sx=shake*std::sin(time*31), sy=shake*std::cos(time*27);

    constexpr int count=105;
    constexpr Paint skins[]={{1,1,1,1},{1,.8f,.62f,1},{1,1,1,1},{.8f,1,.72f,1},{1,.76f,.95f,1},{.8f,.6f,.45f,1},{.72f,.95f,1,1}};
    float range=W*1.5f;
    for (int i=0; i<count; ++i) {
        // Back to front. They keep coming for most of the time.
        float depth=float(i)/count, size=H*(.13f+.21f*depth), ground=H*(.36f+.72f*depth)+sy;
        float born=.2f+(whole-7)*std::pow(scatter(i,1),1.35f), age=t-born;
        if (age<0) continue;
        int kind=int(scatter(i,3)*12);
        float way=scatter(i,4)<.5f ? 1.f : -1.f, speed=W*(.1f+.26f*scatter(i,5))*(1+.5f*wild);
        auto along=[&](float a) {
            float d=std::fmod(speed*std::max(0.f,a),range);
            return (way>0 ? d-W*.25f : W*1.25f-d)+sx;
        };
        float x=along(age), tempo=7+5*scatter(i,6), hop=std::abs(std::sin(time*tempo+i)), rock=.16f*std::sin(time*tempo+i*2);
        Paint skin=skins[size_t(scatter(i,7)*6.99f)];
        int pose=i%3 ? Crazy : Squawk;
        if (kind<=3) {                                      // Loses his head, looks for it, puts it back on
            float cycle=std::fmod(age+scatter(i,9)*4,9.f)-2.5f;
            if (cycle>0 && cycle<5.5f) {
                pose=Headless;
                float fly=H*(.2f+.25f*scatter(i,10))*std::exp(-cycle*.35f)*std::abs(std::sin(cycle*3.4f+.5f));
                float hx=x+way*size*.3f+std::sin(cycle*1.1f)*size*1.6f*(scatter(i,11)<.5f ? 1 : -1);
                p.art(LooseHead,hx,ground-size*.5f*std::max(0.f,1-cycle*.9f)-fly-size*.12f,size*.5f,cycle*(5+4*scatter(i,12)),skin);
            }
        } else if (kind<=6) {                               // Lays an egg wherever he happens to be
            pose=Laying;
            constexpr float every=1.15f;
            float last=std::floor(age/every)*every;
            for (int k=0; k<4; ++k) {
                float when=last-k*every, a=age-when;
                if (when<=0) break;
                int n=i*31+int(when/every+.5f);
                float ex=along(when)-way*size*.38f, drop=std::min(1.f,a*3.2f);
                if (std::abs(along(when+a)-along(when))>W) continue;
                if (a<2.1f) p.art(eggPicture(n),ex,ground-size*.28f*(1-drop*drop)-size*.07f,size*.25f,a<.35f ? a*9 : .15f*std::sin(time*9+n));
                else if (n%3) p.art(Splat,ex,ground-size*.03f,size*.4f,float(n));
                else p.art(Chick,ex,ground-size*(.13f+.12f*std::abs(std::sin(time*8+n))),size*.32f);
            }
        } else if (kind==7) {                               // Came for the music
            pose=Disco;
            x=W*(.04f+.92f*scatter(i,8))+sx;
            ground-=H*1.2f*std::max(0.f,1-age*1.6f);
            way=std::sin(time*3.5f+i)>0 ? 1.f : -1.f;
        } else if (kind==8) {                               // Thinks he can fly
            pose=Flying;
            ground-=H*(.12f+.1f*std::sin(time*2+i));
            rock=.3f*std::sin(time*5+i);
        } else if (kind==9) { pose=Naked; skin={}; }
        else if (kind==10) { rock=age*way*7; pose=Pushing; hop=.4f; } // Rolls along
        p.cut(pose,x,ground-size*(.42f+.16f*hop),size*way,size*(1+.09f*std::sin(time*tempo*2+i)),rock,skin);
    }
    // Now and then somebody gets much too close to the glass.
    for (int i=0; i<4; ++i) {
        float a=(t-6.2f-i*(whole-7)/4)/1.9f;
        if (a<=0 || a>=1) continue;
        float up=std::sin(a*pi), side=i%2 ? .8f : .2f;
        constexpr int faces[]={Crazy,Slot::Hen,LooseHead,Naked};
        p.cut(faces[i],W*side,H*(1.62f-.86f*up),H*(i%2 ? -1.35f : 1.35f),H*1.35f,.12f*std::sin(time*17));
    }
    constexpr const char* shouts[]={"BOK!","MY HEAD!","EGG!","BOKBOKBOK!","AAAAAH!","WHO’S THERE?","CLUCK!","WRONG HEAD!","MOM?!","CORN!"};
    for (int i=0; i<5; ++i) {
        float a=t*.8f+i*.2f, part=a-std::floor(a);
        int n=int(std::floor(a))*5+i;
        if (t<2.5f+i*3 || part<.05f) continue;
        float side=std::max(H*.2f,(W/2-H*.36f)*(.3f+.4f*scatter(n,1)));
        p.bold(shouts[(n*7)%10],n%2 ? W-side : side,H*(.36f+.12f*i)-H*.08f*part,H*.055f,0,
               fade(hue(n*1.7f,1.6f),std::min(1.f,(1-part)*3)),W*.3f,pop(part*3));
    }
    // The disco ball throws spots over everybody.
    for (int i=0; i<14; ++i) {
        float a=time*.7f+i*.45f;
        p.glow(W*(.5f+.55f*std::sin(a)),H*(.5f+.45f*std::cos(a*1.3f+i)),H*.03f,H*.02f,H*.045f,fade(hue(float(i),1.5f),.3f));
    }
    for (int s:{-1,1}) p.art(Speaker,W*.5f+s*(W*.5f-H*.11f),H*.13f,H*.24f*(1+.05f*std::abs(std::sin(time*8.9f))));
    p.art(DiscoBall,W/2+std::sin(time*1.7f)*H*.42f,H*.36f,H*.2f);
    for (int i=0; i<10; ++i) {
        float a=t*.35f+scatter(i,21), part=a-std::floor(a);
        p.art(Note,W*(.05f+.9f*scatter(i+int(a)*10,22)),H*(1-part),H*.075f,.4f*std::sin(time*4+i),fade(hue(i*.9f,1.6f),std::min(1.f,3*(1-part))));
    }

    // The free spins in the middle of it all
    if (v.freeSpin>=0) {
        float y=H*.53f+H*.008f*std::sin(time*9), w=H*.2f, h=H*.25f, grow=pop((t-float(Slot::freeFrom))*1.2f);
        if (grow>.9f) {
            bool still=!v.reels[2].moving, good=still && v.gain>0;
            p.glow(W/2,y,H*.68f,h,H*.07f,{.05f,.01f,.08f,.7f});
            p.box(W/2,y,H*.7f,h+H*.05f,H*.035f,good ? blend(yellow,{1,.35f,.2f,1},.5f+.5f*std::cos(time*11)) : yellow);
            p.box(W/2,y,H*.68f,h+H*.03f,H*.03f,{.06f,.035f,.11f,1});
            for (int i=0; i<3; ++i) {
                float x=W/2+(i-1)*H*.222f;
                reel(v.reels[size_t(i)],x,y,w,h,H*.17f,H*.165f,{.84f,.8f,.95f,1});
                shade(x,y,w,h);
            }
            p.bold("FREE SPIN "+std::to_string(v.freeSpin+1)+" OF "+std::to_string(v.spins),W/2,y-h/2-H*.055f,H*.045f,0,cream);
            if (good) p.bold("+"+Slot::grouped(v.gain),W/2,y+h/2+H*.065f,H*.085f,0,yellow,W*.9f,pop(float(v.reels[2].still)));
        }
    } else p.bold(std::to_string(v.spins)+" FREE SPINS!",W/2,H*.53f,H*.15f,0,yellow,W*.9f,slam(at-.5f));
    // The counter
    float y=H*.12f, size=H*(.125f+.02f*wild);
    p.glow(W/2,y,H*.7f,H*.06f,H*.12f,{.05f,.01f,.08f,.75f});
    p.digits(Slot::grouped(v.points),W/2+H*.004f*std::sin(time*37)*wild,y,size,yellow);
    p.bold("POINTS",W/2,y+size*.78f,H*.04f,0,cream);
    if (t>whole-.8f) p.box(W/2,H/2,W+4,H+4,0,{1,.97f,.9f,smooth((t-whole+.8f)/.8f)});
    banner(H*.95f,yellow,.045f);
}

void Renderer::SlotScene::rain() {
    bool done=v.phase==Phase::Prize;
    float t=done ? float(Slot::catchSeconds) : at, ground=H*.88f, perch=H*.27f, reach=std::min(W*.21f,H*.36f);
    auto laneX=[&](float lane) { return W/2+(lane-1.5f)*reach; };
    p.use(pictures);
    p.slope(0,ground,{.32f,.66f,.93f,1},{.86f,.95f,.98f,1});
    p.glow(W*.9f,H*.12f,H*.08f,H*.08f,H*.2f,{1,.95f,.6f,.8f});
    p.box(W*.9f,H*.12f,H*.13f,H*.13f,H*.065f,{1,.92f,.45f,1});
    for (int i=0; i<5; ++i) {
        float x=std::fmod(scatter(i,1)*W*1.4f+time*W*.012f*(1+scatter(i,2)),W*1.4f)-W*.2f;
        p.box(x,H*(.06f+.45f*scatter(i,3)),H*.26f,H*.055f,H*.03f,{1,1,1,.75f});
        p.box(x+H*.02f,H*(.035f+.45f*scatter(i,3)),H*.14f,H*.06f,H*.03f,{1,1,1,.75f});
    }
    p.art(Henhouse,W*.09f,ground-H*.14f,H*.34f);
    p.art(Hay,W*.93f,ground-H*.09f,H*.24f);
    p.slope(ground-H*.02f,H,{.45f,.7f,.3f,1},{.24f,.44f,.18f,1});
    for (int i=0; i<Slot::lanes; ++i) {
        bool here=i==v.lane && !done;
        p.box(laneX(float(i)),(perch+ground)/2,reach*.8f,ground-perch,H*.02f,{1,1,1,here ? .2f : .07f});
        p.box(laneX(float(i)),ground+H*.028f,reach*.8f,H*.045f,H*.015f,here ? Paint{1,.72f,.1f,1} : Paint{.12f,.2f,.08f,.55f});
        p.text(std::to_string(i+1),laneX(float(i)),ground+H*.028f,H*.036f,0,here ? ink : cream);
    }
    // Four hens on a perch, each with a favorite spot
    p.box(W/2,perch+H*.012f,reach*4.3f,H*.024f,H*.012f,{.45f,.27f,.13f,1});
    for (int i=0; i<Slot::lanes; ++i) {
        float push=0;
        for (const auto& d:v.rain) if (d.lane==i) {
            float a=t-float(d.at-d.fall);
            if (a>-.35f && a<.2f) push=std::max(push,1-std::abs(a+.05f)/.3f);
        }
        float size=H*.25f;
        p.cut(push>.1f ? int(Pushing) : int(Normal),laneX(float(i)),perch-size*(.41f-.04f*push),size*(1+.15f*push),size*(1-.15f*push),
              .04f*std::sin(time*3+i),{1,.97f-.1f*(i%2),.92f-.2f*(i%3),1});
    }
    // Carmelo carries the basket on his head.
    float slide=smooth(float(v.laneSince)/.13f), x=laneX(v.laneBefore+(v.lane-v.laneBefore)*slide);
    float lean=slide<1 ? (v.lane>v.laneBefore ? .2f : -.2f) : 0, size=H*.3f, rim=ground-H*.335f;
    int caught=0;
    float shock=9;
    for (const auto& d:v.rain) if (d.caught && d.kind!=Slot::Rain::Rotten) ++caught;
        else if (d.caught) shock=std::min(shock,std::max(0.f,t-float(d.at)));
    float bump=0;
    for (const auto& d:v.rain) if (d.caught && t>=d.at && t<d.at+.18) bump=1-float(t-d.at)/.18f;
    // Everything in the air, and what became of it
    for (int i=0; i<Slot::basketSize; ++i) {
        const auto& d=v.rain[size_t(i)];
        float a=float(t-(d.at-d.fall))/float(d.fall), after=t-float(d.at), ex=laneX(float(d.lane));
        bool rotten=d.kind==Slot::Rain::Rotten, golden=d.kind==Slot::Rain::Golden;
        int picture=rotten ? int(BadEgg) : golden ? int(GoldenEgg) : eggPicture(i);
        if (a>=0 && a<1) {
            float y=perch+H*.03f+(rim-perch-H*.03f)*std::pow(a,1.7f);
            if (rotten || golden) p.glow(ex,y,H*.05f,H*.05f,H*.06f,rotten ? Paint{.5f,.9f,.1f,.5f} : Paint{1,.85f,.2f,.7f});
            p.art(picture,ex,y,H*(golden ? .115f : .1f),(i%2 ? 1 : -1)*a*4);
        } else if (after>=0 && !d.caught && after<1.6f) {
            float drop=std::min(1.f,after/.16f), y=rim+(ground-H*.01f-rim)*drop;
            if (drop<1) p.art(picture,ex,y,H*.1f,(i%2 ? 1 : -1)*4.f);
            else p.art(Splat,ex,y,H*.16f*pop(after-.12f),float(i),rotten ? Paint{.55f,.8f,.25f,std::min(1.f,(1.6f-after)*2)} : Paint{1,1,1,std::min(1.f,(1.6f-after)*2)});
        }
        if (after>=0 && after<.9f && d.caught)
            p.bold(rotten ? "−3" : golden ? "+5" : "+1",ex+H*.09f,rim-H*.06f-after*H*.13f,H*(rotten || golden ? .075f : .055f),0,
                   fade(rotten ? Paint{.65f,1,.2f,1} : golden ? yellow : cream,std::min(1.f,(1-after/.9f)*2)),1e6f,pop(after));
    }
    float hop=slide<1 ? .07f : .02f*std::abs(std::sin(time*8));
    p.glow(x,ground,size*.4f,H*.005f,H*.03f,{0,0,0,.35f});
    p.cut(shock<1 ? int(Crazy) : done ? int(Proud) : int(Squawk),x,ground-size*(.41f+hop),v.lane<v.laneBefore ? -size : size,size,lean,
          shock<1 ? Paint{.75f,1,.5f,1} : Paint{});
    basket(x+lean*H*.1f,rim+H*.045f+bump*H*.012f,H*.19f*(1+.06f*bump),std::min(caught,26));

    if (done) {
        confetti(at,v.score>=20 ? 90 : 30,false);
        prize(H*.47f);
        bubble(v.score>=20 ? "Nobody move.\nNOBODY." : "I have yolk\neverywhere.",x+size*.5f,ground-size*.75f,H*.04f,1,at-.8f);
    } else {
        int left=0;
        for (const auto& d:v.rain) left+=t<d.at;
        p.bold(std::to_string(v.score)+(v.score==1 ? " egg" : " eggs"),W/2,H*.37f,H*.09f,0,yellow);
        p.bold(std::to_string(left)+" left",W/2,H*.445f,H*.036f,0,cream);
        const char* words=t<2.6f ? "Eggs? On\nMY head?!" : shock<1.2f ? "EWWWW!" : t>30 && t<33 ? "SLOWER!\nSLOWER!" : nullptr;
        bubble(words,x+size*.45f,ground-size*.7f,H*.038f,1,t<2.6f ? t-.4f : t>30 ? t-30 : shock);
    }
    banner(H*.965f,done ? yellow : cream,.04f);
}

// Things that happen while the reels turn. The reels stay readable while the player decides.
void Renderer::SlotScene::nonsense(float bx,float stage,float cx,float floor,float big) {
    float t=float(v.elapsed);
    bool tall=W<1.35f*H;
    float unit=tall ? std::min(H*.75f,W)*.6f : H;
    switch (v.surprise) {
    case Surprise::Blackout: {
        float dark=smooth((t-.5f)/.12f)*(1-smooth((t-1.75f)/.4f));
        if (dark<=0) break;
        p.box(W/2,H/2,W+4,H+4,0,{.01f,.005f,.03f,.95f*dark});
        for (int i=0; i<9; ++i) {                           // Somebody is always watching
            if (t<.75f+.07f*i || std::fmod(t*1.3f+scatter(i,3),1.f)<.12f) continue;
            float x=W*(.06f+.88f*scatter(i,41)), y=H*(.12f+.76f*scatter(i,42)), s=H*(.018f+.018f*scatter(i,43));
            for (int e:{-1,1}) {
                p.box(x+e*s*.75f,y,s,s*1.25f,s*.5f,{1,1,.92f,dark});
                p.box(x+e*s*.75f+s*.15f*std::sin(time*2+i),y,s*.45f,s*.5f,s*.25f,{.05f,.02f,.05f,dark});
            }
        }
        break;
    }
    case Surprise::Ufo: {
        float in=smooth((t-.35f)/.8f), out=smooth((t-3.3f)/1.2f), s=std::min(big*.8f,H*.36f);
        float x=cx+(1-in)*(-W*.4f)+out*W*1.2f, y=floor-big*1.32f-out*H*.5f+H*.012f*std::sin(time*5);
        if (t>1.05f && t<3.15f) for (int i=0; i<48; ++i) {
            float part=(i+.5f)/48, wide=s*(.35f+.75f*part);
            p.box(x,y+(floor-y)*part,wide,(floor-y)/48,0,{.6f,1,.75f,(.2f+.05f*std::sin(time*14-i*.3f))*std::min(1.f,(3.15f-t)*4)});
        }
        p.glow(x,y+s*.08f,s*.9f,s*.1f,s*.25f,{.4f,1,.7f,.5f});
        p.box(x,y-s*.13f,s*.46f,s*.4f,s*.2f,{.6f,.9f,1,.75f});
        p.art(Slot::Hen,x,y-s*.15f,s*.27f,.1f*std::sin(time*7));
        p.box(x,y,s*1.15f,s*.22f,s*.11f,{.55f,.58f,.7f,1});
        p.box(x,y-s*.03f,s*1.05f,s*.12f,s*.06f,{.78f,.8f,.9f,1});
        for (int i=0; i<6; ++i) p.box(x+(i-2.5f)*s*.17f,y+s*.055f,s*.055f,s*.055f,s*.03f,int(time*5+i)%3 ? Paint{.35f,.3f,.45f,1} : Paint{1,.85f,.3f,1});
        break;
    }
    case Surprise::Giant: {
        // Half a face at the edge, and it blinks at the reels.
        float up=smooth((t-.45f)/.9f)*(1-smooth((t-4.1f)/.8f)), s=tall ? H*.55f : H*1.25f;
        p.cut(Squawk,W+s*(.42f-.42f*up),H*(tall ? .95f : 1.02f)-H*.012f*std::abs(std::sin(time*5)),-s,s,-.05f*std::sin(time*2));
        if (up>.9f) bubble("Did you eat?",W-s*.4f,H*(tall ? .79f : .42f),unit*.05f,-1,t-1.5f);
        break;
    }
    case Surprise::Parade:
        for (int i=0; i<14; ++i) {
            float x=W*(-.05f+.3f*(t-.3f))-i*H*.1f, hop=std::abs(std::sin(time*11+i*1.3f)), s=i ? H*.085f : H*.16f;
            if (x>-H*.2f && x<W+H*.2f) p.art(i ? int(Chick) : int(Crazy),x,H*(tall ? .985f : .9f)-s*(.42f+.13f*hop),s,.12f*std::sin(time*11+i));
        }
        break;
    case Surprise::Parachute: {
        float fall=std::clamp((t-.35f)/3.25f,0.f,1.f), s=unit*.2f, x=(tall ? W*.86f : bx+std::max(stage*.95f,(W/2-stage*.7f)*.62f+stage*.7f))+unit*.07f*std::sin(t*2.4f)*(1-fall);
        float y=-H*.25f+(H*(tall ? 1.08f : 1.1f))*fall, after=t-3.6f;
        if (after<0) p.art(Parachute,x,y-s*.95f,s*1.5f,.15f*std::sin(t*2.4f));
        else p.cut(Parachute,x+s*.3f,H*.9f,s*1.7f,s*.45f*std::max(.25f,1-after*2),.1f);
        p.art(after<0 ? int(Flying) : int(Proud),x,after<0 ? y : y-H*.09f*std::abs(std::sin(after*6))*std::exp(-after),s,after<0 ? .3f*std::sin(t*2.4f) : 0);
        break;
    }
    case Surprise::Disco: {
        float on=smooth((t-.3f)/.4f)*(1-smooth((t-4.2f)/.6f));
        p.line(W/2,-H*.05f,W/2,H*(.12f*on-.06f),H*.006f,{.7f,.7f,.8f,1});
        for (int i=0; i<16; ++i) {
            float a=time*.9f+i*.4f;
            constexpr Paint spots[]={{1,.35f,.6f,1},{.4f,.8f,1,1},{1,.85f,.3f,1},{.5f,1,.5f,1}};
            float x=W*(.5f+.5f*std::sin(a+i)), y=H*(.5f+.48f*std::cos(a*1.3f+i));
            for (float s:{.09f,.06f,.03f}) p.box(x,y,H*s,H*s,H*s/2,fade(spots[i%4],.16f*on));
        }
        p.art(DiscoBall,W/2,H*(.16f*on-.1f),H*.17f);
        for (int i=0; i<8; ++i) {
            float a=t*.5f+scatter(i,21), part=a-std::floor(a), side=i%2 ? 1.f : -1.f;
            p.art(Note,W/2+side*(stage*.8f+(W/2-stage*.8f)*scatter(i,22)),H*(1-part),H*.065f,.4f*std::sin(time*4+i),fade(laneColors[i%4],on*std::min(1.f,3*(1-part))));
        }
        break;
    }
    case Surprise::Eggs:
        for (int i=0; i<7; ++i) {
            float a=t-.5f-.38f*i;
            if (a<-.3f || a>3.2f) continue;
            // Around the reels, never on them
            float x=i%2 ? bx+stage*(.72f+.35f*scatter(i,51)) : bx-stage*(.72f+.35f*scatter(i,51)), y=H*(.14f+.62f*scatter(i,52));
            x=std::clamp(x,unit*.1f,W-unit*.1f);
            if (a<0) { float s=1+a/.3f; p.art(eggPicture(i),x+(W/2-x)*(1-s)*.5f,y+H*.3f*(1-s),unit*(.06f+.2f*s),s*9); continue; }
            p.art(Splat,x,y+H*.05f*a*a*.6f,unit*.25f*pop(a+.05f),float(i),{1,1,1,std::min(1.f,(3.2f-a)*1.5f)});
        }
        break;
    case Surprise::Quake:
        for (int i=0; i<4; ++i) {
            float a=t-.4f-.75f*i;
            if (a<=0 || a>1.5f) continue;
            for (int k=0; k<9; ++k) {                       // Dust and feathers from the ceiling
                float x=W*scatter(i*9+k,61);
                if (k<4) p.art(Slot::Feather,x+H*.03f*std::sin(a*8+k),H*(-.04f+.5f*a*(.6f+scatter(k,62))),H*.055f,a*5+k,{1,1,1,std::min(1.f,(1.5f-a)*2)});
                else p.glow(x,H*(a*.5f*(.4f+scatter(k,63))),H*.01f,H*.02f,H*.035f,{.75f,.68f,.6f,.35f*(1-a/1.5f)});
            }
        }
        break;
    case Surprise::None: break;
    }
}

// The time that is left, as a bar at the top.
void Renderer::SlotScene::clock(double left,double whole) {
    float part=float(std::clamp(left/whole,0.,1.));
    p.box(W/2,H*.035f,H*.8f+H*.012f,H*.03f,H*.015f,{.05f,.03f,.08f,.6f});
    p.box(W/2-H*.4f*(1-part),H*.035f,H*.8f*part,H*.018f,H*.009f,part<.25f ? Paint{1,.42f,.25f,1} : yellow);
}

// The quick games: a title over the scene, the game itself, and a small prize.
void Renderer::SlotScene::quick() {
    if (v.phase==Phase::Ready && at<Slot::titleFrom) { board(); return; }
    p.use(pictures);
    if (v.mini==Mini::Whack) whack();
    else if (v.mini==Mini::Race) race();
    else if (v.mini==Mini::Buckets) buckets();
    else if (v.mini==Mini::Road) road();
    else if (v.mini==Mini::Tower) tower();
    else if (v.mini==Mini::Choir) choir();
    else slaughter();
    if (v.phase==Phase::Ready) {
        float at=this->at-float(Slot::titleFrom);
        p.box(W/2,H/2,W+4,H+4,0,{.1f,.03f,.16f,.6f});
        rays(W/2,H*.44f,.5f,{.85f,.6f,1,.12f});
        constexpr const char* hints[]={"","Hit the fox. Never hit Carmelo.","Bet on one hen. Then cheer!","Don’t lose sight of him.","One hop is one lane. Look both ways!","Drop every hen onto the others.","Listen. Then sing it back!","Chop when one runs over the block. They want out!"};
        float tag=pop(at*1.2f);
        p.box(W/2,H*.24f,H*.42f*tag,H*.085f*tag,H*.043f*tag,{.6f,.3f,1,1});
        p.text("QUICK GAME",W/2,H*.24f,H*.05f,0,{1,1,1,std::min(1.f,at*4)});
        p.bold(v.message,W/2,H*.43f,H*.17f,0,yellow,W*.92f,slam(at-.05f));
        p.bold(hints[int(v.mini)],W/2,H*.62f,H*.055f,0,fade(cream,smooth((at-.5f)/.3f)),W*.92f);
        for (int i=0; i<3; ++i) {
            float on=pop(at-1.1f-.4f*i), x=W/2+(i-1)*H*.1f;
            p.box(x,H*.76f,H*.05f,H*.05f,H*.025f,{1,1,1,.2f});
            if (on>0) p.box(x,H*.76f,H*.05f*on,H*.05f*on,H*.025f*on,i<2 ? yellow : Paint{.4f,.95f,.45f,1});
        }
        return;
    }
    bool treat=v.phase==Phase::Treat;
    if (treat) {
        if (v.treatTenths>=3) confetti(at,40,false);
        if (float size=pop(at-(v.flat ? 1.1f : .35f)); size>0) {
            p.glow(W/2,H*.43f,H*.45f,H*.06f,H*.15f,{.05f,.02f,.05f,.75f});
            p.bold("+ "+Slot::credits(v.treat),W/2,H*.43f,H*.12f,0,yellow,W*.94f,size);
        }
    }
    banner(H*.95f,treat ? yellow : cream,.045f);
}

void Renderer::SlotScene::whack() {
    float t=float(v.playing), hole=H*.76f, size=H*.36f, gap=std::min(H*.33f,laneX(1)-laneX(0)-H*.015f);
    p.slope(0,H*.6f,{.14f,.1f,.36f,1},{.93f,.52f,.45f,1});
    p.glow(W*.8f,H*.17f,H*.06f,H*.06f,H*.14f,{1,.95f,.75f,.4f});
    p.box(W*.8f,H*.17f,H*.13f,H*.13f,H*.065f,{1,.96f,.82f,1});
    for (int i=0; i<5; ++i) p.box(W*(.02f+.26f*i),H*.6f,W*.42f,H*(.2f+.1f*scatter(i,8)),H*.14f,{.2f,.24f,.32f,1});
    p.slope(H*.55f,H,{.36f,.56f,.27f,1},{.17f,.32f,.16f,1});
    p.art(Henhouse,W*.13f,H*.44f,H*.34f);
    for (int i=0; i<int(W/(H*.09f))+1; ++i) p.box(i*H*.09f,H*.575f,H*.045f,H*.15f,H*.015f,{.62f,.42f,.27f,1});
    for (float y:{.545f,.6f}) p.box(W/2,H*y,W+4,H*.022f,0,{.52f,.34f,.21f,1});
    int ready=v.phase==Phase::Whack;
    for (int i=0; i<Slot::lanes; ++i) {
        float x=laneX(i), beat=ready && v.lane==i && v.laneSince<.2 ? 1.f : 0.f;
        p.box(x,hole+H*.005f,gap,H*.095f,H*.047f,{.3f,.19f,.11f,1});
        p.box(x,hole,gap-H*.05f,H*.065f,H*.032f,{.07f,.04f,.04f,1});
        for (int k=0; k<Slot::popups; ++k) {
            const auto& o=v.pops[size_t(k)];
            float a=t-float(o.at), late=a-float(o.up), hit=o.hit<0 ? -1 : t-float(o.hit);
            if (v.phase==Phase::Ready || o.lane!=i || a<0 || a>float(o.up)+.9f) continue;
            float up=std::min(1.f,a/.1f)*(1-smooth(late/.14f)), squash=1;
            if (hit>=0) {
                squash=.5f+.18f*std::sin(hit*30)*std::exp(-hit*9);
                up=1-smooth((hit-.4f)/.2f);
            }
            float h=size*squash, w=size*(1.6f-.6f*squash), face=o.fox ? .5f : .47f;
            if (up>0) p.cut(o.fox ? int(Slot::Fox) : int(Squawk),x,hole+H*.012f+h*face-up*h*(o.fox ? .97f : .9f),w,h,
                            hit<0 ? .05f*std::sin(time*13) : 0,hit>=0 && !o.fox ? Paint{1,.8f,.75f,1} : Paint{},1,hole+H*.015f);
            if (hit>=0 && hit<.8f) {
                for (int s=0; s<5; ++s) {
                    float b=s*2*pi/5+time*5;
                    p.art(Star,x+std::cos(b)*H*.14f,hole-H*.25f+std::sin(b)*H*.04f,H*.055f,b,{1,1,1,std::min(1.f,(.8f-hit)*4)});
                }
                p.bold(o.fox ? "BONK! +1" : "OUCH! −1",x-H*.07f,hole-H*(.42f+.08f*hit),H*.065f,0,fade(o.fox ? yellow : Paint{1,.45f,.3f,1},std::min(1.f,(.8f-hit)*4)),1e6f,pop(hit+.03f));
            } else if (o.fox && o.hit<0 && late>0 && late<.7f)
                p.bold("heh heh",x,hole-H*(.1f+.08f*late),H*.045f,0,fade(cream,1-late/.7f));
        }
        // The front of the hole hides where he comes from.
        p.box(x,hole+H*.034f,gap-H*.02f,H*.036f,H*.018f,{.42f,.28f,.16f,1});
        p.box(x,hole+H*.085f,H*.075f,H*.06f,H*.018f,beat>0 ? yellow : laneColors[i]);
        p.text(std::to_string(i+1),x,hole+H*.085f,H*.045f,0,ink);
    }
    if (ready && v.laneSince<.4) {
        // The mallet comes down from the right.
        float a=float(v.laneSince), down=smooth(a/.07f), angle=-1.1f-1.78f*down+.5f*smooth((a-.2f)/.2f);
        float px=laneX(v.lane)+H*.29f, py=hole-H*.17f, reach=H*.3f, hx=px+std::cos(angle)*reach, hy=py+std::sin(angle)*reach;
        p.line(px,py,hx,hy,H*.022f,{.72f,.5f,.3f,1});
        p.box(hx,hy,H*.1f,H*.17f,H*.02f,{.55f,.2f,.13f,1},angle);
        p.box(hx,hy,H*.1f,H*.09f,0,{.82f,.32f,.2f,1},angle);
    }
    if (v.phase!=Phase::Ready) {
        clock(v.phase==Phase::Whack ? v.left : 0,Slot::whackSeconds);
        p.art(Slot::Fox,W/2-H*.09f,H*.14f,H*.13f);
        p.bold(std::to_string(v.hits),W/2,H*.14f,H*.1f,-1,yellow);
    }
}

void Renderer::SlotScene::race() {
    float t=float(v.playing), top=H*.33f, lane=H*.135f, from=W*.13f, way=W*.7f;
    bool running=v.phase==Phase::Race && !v.picking;
    p.slope(0,top,{.35f,.7f,.95f,1},{.8f,.93f,1,1});
    // The stands are full.
    p.slope(H*.1f,top,{.45f,.24f,.3f,1},{.3f,.16f,.24f,1});
    int seats=int(W/(H*.085f))+2;
    for (int row=0; row<3; ++row) for (int i=0; i<seats; ++i) {
        int n=row*40+i;
        float hop=std::abs(std::sin(time*(running ? 9 : 3)+n*1.7f))*H*(running ? .018f : .006f);
        p.art(n%3 ? int(Slot::Carmelo) : int(Slot::Hen),(i+.5f*(row%2))*H*.085f,H*(.135f+.06f*row)-hop,H*.085f,0,skins[size_t(n*7%4)]);
    }
    for (int i=0; i<seats; ++i) p.box(i*H*.085f,H*.07f+H*.01f*(i%2),H*.05f,H*.05f,0,laneColors[i%4],pi/4);
    p.slope(top,H,{.8f,.55f,.35f,1},{.62f,.38f,.22f,1});
    p.box(W/2,top,W+4,H*.02f,0,{1,.97f,.92f,1});
    float size=H*.205f;
    for (int i=0; i<Slot::lanes; ++i) {
        float y=top+lane*(i+1);
        if (i==v.lane && v.phase!=Phase::Ready) p.box(W/2,y-lane/2,W+4,lane-4,0,{1,.9f,.3f,.3f+.08f*std::sin(time*6)});
        p.box(W/2,y,W+4,H*.006f,0,{1,.95f,.88f,.75f});
    }
    float goal=from+way+size*.3f;
    for (int k=0; k<16; ++k) for (int c=0; c<2; ++c)
        p.box(goal+(c-.5f)*lane/4,top+(k+.5f)*lane/4,lane/4+1,lane/4+1,0,(k+c)%2 ? Paint{.1f,.08f,.1f,1} : Paint{1,1,1,1});
    for (int i=0; i<Slot::lanes; ++i) {
        float run=float(v.run[size_t(i)]), x=from+run*way, y=top+lane*(i+1)-H*.012f;
        bool home=run>=1, moving=running && run<1.115f;
        float hop=moving ? std::abs(std::sin(time*15+i)) : home ? std::abs(std::sin(time*7+i))*.7f : .15f*std::abs(std::sin(time*3+i));
        p.glow(x,y,size*.35f,H*.004f,H*.02f,{0,0,0,.35f});
        if (moving) for (int k=0; k<4; ++k) {
            float a=std::fmod(time*3+k*.25f+i*.1f,1.f);
            p.glow(x-size*(.3f+.5f*a),y-H*.02f*a,H*.006f,H*.005f,H*(.01f+.018f*a),{.95f,.8f,.6f,.6f*(1-a)});
        }
        p.art(home ? int(Proud) : moving ? int(Crazy) : int(Normal),x,y-size*(.42f+.12f*hop),size,moving ? .1f*std::sin(time*15+i) : 0,skins[size_t(i)]);
        float by=y-size*(.31f+.12f*hop);
        p.box(x-size*.02f,by,size*.25f,size*.25f,size*.06f,{1,1,1,1});
        p.box(x-size*.02f,by,size*.22f,size*.22f,size*.05f,laneColors[i]);
        p.text(std::to_string(i+1),x-size*.02f,by,size*.2f,0,ink);
        if (i==v.lane && v.phase!=Phase::Ready) {
            float bob=H*.008f*std::sin(time*8);
            if (v.phase==Phase::Treat && v.place==1) p.art(Crown,x+size*.05f,y-size*(.95f+.12f*hop),size*.42f);
            else p.bold("YOURS",std::max(x-size*.95f,H*.09f),y-lane*.42f+bob,H*.036f,0,yellow);
        }
    }
    if (v.phase==Phase::Treat) {
        constexpr const char* places[]={"","1st","2nd","3rd","4th"};
        p.glow(W/2,H*.2f,H*.12f,H*.03f,H*.1f,{.05f,.02f,.05f,.8f});
        p.bold(places[std::clamp(v.place,0,4)],W/2,H*.2f,H*.14f,0,v.place==1 ? yellow : cream,1e6f,slam(at));
    } else if (v.picking) {
        int left=std::max(1,int(std::ceil(Slot::raceBet-t)));
        p.bold("PLACE YOUR BET!  "+std::to_string(left),W/2,H*.2f,H*.085f,0,yellow,W*.9f);
    } else if (running && t<Slot::raceBet+1) p.bold("GO!",W/2,H*.2f,H*.17f,0,yellow,W*.9f,slam(t-float(Slot::raceBet)));
}

void Renderer::SlotScene::buckets() {
    float t=float(v.playing), table=H*.7f, apart=std::min(H*.35f,W*.235f), size=std::min(H*.36f,apart*1.03f);
    auto spot=[&](double lane) { return W/2+float(lane-1.5)*apart+(W>1.5f*H ? H*.09f : 0); };
    bool ready=v.phase==Phase::Ready, treat=v.phase==Phase::Treat;
    // A tent at the fair
    p.slope(0,table,{.5f,.07f,.12f,1},{.72f,.16f,.17f,1});
    for (int i=-4; i<=4; ++i) {
        float a=i*.21f;
        p.box(W/2+std::sin(a)*H*.75f,-H*.05f+std::cos(a)*H*.75f,H*.085f,H*1.6f,0,{1,.93f,.82f,.9f},-a);
    }
    p.glow(W/2,H*.45f,H*.5f,H*.2f,H*.4f,{1,.85f,.5f,.35f});
    p.slope(table-H*.03f,H,{.52f,.3f,.17f,1},{.27f,.14f,.09f,1});
    p.box(W/2,table-H*.03f,W+4,H*.012f,0,{.78f,.52f,.3f,1});
    std::array<int,Slot::lanes> order{0,1,2,3};
    auto swing=[&](int i) { return ready ? 0.f : float(v.swing[size_t(i)]); };
    std::sort(order.begin(),order.end(),[&](int a,int b) { return swing(a)<swing(b); });
    for (int i=0; i<Slot::lanes; ++i) {
        bool mine=v.lane==i && treat;
        float beat=v.picking ? 1+.09f*std::sin(time*8+i*1.2f) : 1, y=table+H*.125f;
        p.box(spot(i),y,H*.09f*beat,H*.08f*beat,H*.022f,mine || v.picking ? yellow : Paint{.95f,.85f,.7f,.55f});
        p.text(std::to_string(i+1),spot(i),y,H*.055f,0,ink);
    }
    for (int i:order) {
        double where=ready ? i : v.bucket[size_t(i)];
        float s=size*(1+.17f*swing(i)), x=spot(where), base=table+H*.03f+H*.075f*swing(i), lift=0;
        bool home=v.under==i, picked=treat && v.lane==int(std::lround(where));
        if (home && !treat) lift=1-smooth((t-1.05f)/.33f);
        if (treat) lift=smooth(picked ? at/.3f : home ? (at-.75f)/.3f : 0);
        p.glow(x,base,s*.55f,H*.006f,H*.025f,{0,0,0,.45f});
        if (home && lift>0) {
            bool found=treat && v.treatTenths>1;
            p.art(found ? int(Proud) : treat ? int(Spa) : int(Squawk),x,base-size*(.36f+(found ? .08f*std::abs(std::sin(time*7)) : 0)),size*.88f,treat ? 0 : .06f*std::sin(time*9));
        } else if (picked && lift>0) p.art(BadEgg,x,base-size*.18f,size*.45f,.15f*std::sin(time*8));
        // Upside down, without the handle
        float y=base-s*.16f-lift*H*.36f;
        p.cut(Basket,x,y,s,s,pi+.12f*lift,{},1,y+s*.165f+s*.05f*lift);
        p.box(x,y+s*.15f,s*.98f,s*.045f,s*.022f,{.93f,.66f,.3f,1},.12f*lift);
    }
    float barker=H*.36f, stand=std::max(H*.12f,W/2-H*.74f);
    if (W>1.5f*H) {
        p.art(Disco,stand,H*.97f-barker*.42f,barker,.04f*std::sin(time*3));
        const char* words=ready ? nullptr : treat ? (v.treatTenths>1 ? "Beginner’s luck." : "Better luck\nnext time!") : v.picking ? "Well? WELL?" : "Step right up!";
        bubble(words,stand+barker*.06f,H*.97f-barker*.92f,H*.036f,1,treat ? at-.8f : v.picking ? t-float(Slot::bucketsOpen) : t-.3f);
    }
    if (v.picking) {
        clock(Slot::bucketsSeconds-t,Slot::bucketsSeconds-Slot::bucketsOpen);
        p.bold("WHERE IS HE?",W/2,H*.15f,H*.11f,0,yellow,W*.9f,1+.03f*std::sin(time*7));
    }
}

void Renderer::SlotScene::vehicle(float x,float y,float way,int kind,float a) {
    constexpr Paint bodies[]={{.9f,.25f,.22f,1},{.25f,.5f,.9f,1},{.95f,.72f,.15f,1},{.3f,.68f,.4f,1},{.62f,.38f,.8f,1}};
    float L=H*.3f, h=H*.052f, base=y+H*.024f;
    Paint body=fade(bodies[kind%5],a), glass=fade({.75f,.92f,1,1},a), dark=fade({.09f,.08f,.1f,1},a);
    p.glow(x,base+H*.012f,L*.9f,H*.004f,H*.015f,{0,0,0,.45f*a});
    p.glow(x+way*(L*.5f+H*.05f),base-h*.4f,H*.06f,H*.01f,H*.03f,{1,.95f,.6f,.4f*a});
    if (kind==1 || kind==3) {
        // A truck with doubtful freight
        p.box(x-way*L*.14f,base-H*.045f,L*.72f,H*.095f,H*.008f,fade({.97f,.95f,.9f,1},a));
        p.box(x+way*L*.37f,base-H*.028f,L*.24f,H*.075f,H*.014f,body);
        p.box(x+way*L*.4f,base-H*.043f,L*.13f,H*.032f,H*.007f,glass);
        p.text(kind==1 ? "HOT SOUP" : "FRESH EGGS",x-way*L*.14f,base-H*.045f,H*.036f,0,fade({.75f,.15f,.12f,1},a),L*.68f);
    } else if (kind==2) {
        p.art(Hay,x-way*L*.18f,base-H*.065f,H*.13f,0,{1,1,1,a});
        p.box(x,base-h*.3f,L,h*.7f,H*.01f,body);
        p.box(x+way*L*.3f,base-h*1.05f,L*.26f,h*1.3f,H*.014f,body);
        p.box(x+way*L*.32f,base-h*1.2f,L*.15f,h*.6f,H*.007f,glass);
    } else {
        p.box(x-way*L*.04f,base-h*1.25f,L*.54f,h*1.2f,H*.024f,body);
        p.box(x-way*L*.04f,base-h*1.25f,L*.46f,h*.75f,H*.015f,glass);
        p.art(kind ? int(Slot::Hen) : int(Slot::Fox),x+way*L*.05f,base-h*1.25f,H*.06f,0,{1,1,1,a});
        p.box(x,base-h*.45f,L,h,H*.02f,body);
    }
    p.box(x+way*L*.47f,base-h*.45f,L*.05f,h*.3f,H*.006f,fade({1,.96f,.7f,1},a));
    for (int s:{-1,1}) {
        p.box(x+s*L*.3f,base+H*.006f,H*.04f,H*.04f,H*.02f,dark);
        p.box(x+s*L*.3f,base+H*.006f,H*.017f,H*.017f,H*.009f,fade({.75f,.75f,.78f,1},a));
    }
}

void Renderer::SlotScene::road() {
    bool ready=v.phase==Phase::Ready;
    float t=float(v.playing), row=H*.125f, first=H*.785f, size=H*.17f;
    auto bank=[&](int step) { return step<=0 ? H*.885f : step<=Slot::roads ? first-row*(step-1) : H*.16f; };
    p.slope(0,H*.24f,{.4f,.68f,.34f,1},{.5f,.76f,.4f,1});
    p.art(Henhouse,W/2+H*.42f,H*.1f,H*.22f);
    p.art(House,W*.1f,H*.1f,H*.2f);
    p.art(Church,W*.9f,H*.07f,H*.26f);
    for (int i=W>1.5f*H ? 0 : 2; i<4; ++i) p.art(Slot::Corn,W/2-H*(.62f-.1f*i),H*.12f,H*.1f,.15f*std::sin(time*2+i));
    for (int i=0; i<3; ++i) p.art(Slot::Hen,W/2+H*(.24f+.1f*i),H*(.185f-.012f*std::abs(std::sin(time*6+i))),H*.085f);
    p.slope(first-row*4.5f,first+row*.5f,{.24f,.24f,.29f,1},{.3f,.3f,.35f,1});
    for (float y:{first-row*4.5f,first+row*.5f}) p.box(W/2,y,W+4,H*.012f,0,{.85f,.83f,.78f,1});
    for (int i=1; i<Slot::roads; ++i) for (float x=-H*.05f; x<W+H*.1f; x+=H*.16f) p.box(x,first-row*(i-.5f),H*.075f,H*.007f,0,{1,1,1,.55f});
    p.slope(first+row*.5f+H*.006f,H,{.42f,.68f,.35f,1},{.24f,.46f,.22f,1});

    // Between his last place and the next one he is in the air.
    float hop=std::clamp(float(v.hopped)/.16f,0.f,1.f), here=bank(v.step), y=here;
    if (v.step>0 && !ready) y=bank(v.step-1)+(here-bank(v.step-1))*smooth(hop)-H*.05f*std::sin(pi*hop);
    auto chicken=[&] {
        float feet=y+H*.035f;
        if (v.flat) {
            p.cut(Crazy,W/2,feet-H*.015f,size*1.35f,size*.34f*(1+.25f*std::exp(-at*5)*std::sin(at*30)),0,{1,.95f,.85f,1});
            for (int i=0; i<9 && at<1.6f; ++i) {
                float a=2*pi*scatter(i,1), far=H*.2f*(1-std::exp(-at*4))*(.5f+scatter(i,2));
                p.art(Slot::Feather,W/2+std::cos(a)*far,feet+std::sin(a)*far*.6f-H*.03f+at*at*H*.05f,H*.05f,at*6+i,{1,.93f,.5f,1-at/1.6f});
            }
            return;
        }
        p.glow(W/2,here+H*.035f,size*.3f,H*.003f,H*.018f,{0,0,0,.35f});
        bool safe=v.step>Slot::roads;
        float jump=safe ? H*.03f*std::abs(std::sin(time*8)) : 0;
        p.art(safe ? int(Proud) : v.step ? int(Crazy) : int(Squawk),W/2,feet-size*.42f-jump,size,v.step && !safe ? .07f*std::sin(time*22) : .04f*std::sin(time*4));
    };
    for (int i=Slot::roads-1; i>=0; --i) {
        if (v.flat && v.step-1==i) chicken();
        float way=i%2 ? 1.f : -1.f, speed=H*.62f, appear=std::min(1.f,t*3);
        double period=Slot::roadPeriod[i], since=v.cars[size_t(i)];
        if (!ready) for (int k=-2; k<=2; ++k) {
            float x=W/2+way*float(since+k*period)*speed;
            if (x>-H*.3f && x<W+H*.3f) vehicle(x,first-row*i,way,i,appear);
        }
        if (!v.flat && v.step-1==i) chicken();
    }
    if (v.step<=0 || v.step>Slot::roads) chicken();
    if (ready) return;
    if (v.flat && at<1) p.bold("HONK!",W/2,y-H*.13f,H*.09f,0,{1,.45f,.3f,1},1e6f,slam(at));
    if (v.phase==Phase::Road) {
        clock(v.left,Slot::roadSeconds);
        if (!v.step) {
            p.bold("HOP!",W/2+H*.24f,H*.885f,H*.075f,0,yellow,1e6f,1+.07f*std::sin(time*9));
            bubble("Why? WHY?",W/2-size*.1f,H*.82f,H*.034f,-1,t-.4f);
        } else p.bold(std::to_string(std::max(0,v.step-1))+" / "+std::to_string(Slot::roads),W/2-H*.33f,y,H*.065f,0,yellow);
    }
}

void Renderer::SlotScene::tower() {
    bool ready=v.phase==Phase::Ready, treat=v.phase==Phase::Treat;
    float t=float(v.playing)+(treat ? at : 0), ground=H*.9f, size=H*.165f, unit=size*.8f, step=size*.6f, hang=H*.185f;
    p.slope(0,ground,{.32f,.62f,.95f,1},{1,.86f,.7f,1});
    p.glow(W*.17f,H*.2f,H*.07f,H*.07f,H*.2f,{1,.95f,.7f,.6f});
    p.box(W*.17f,H*.2f,H*.12f,H*.12f,H*.06f,{1,.93f,.55f,1});
    for (int i=0; i<4; ++i) {
        float x=std::fmod(W*scatter(i,2)+time*H*.012f*(1+i%2),W*1.3f)-W*.15f, y=H*(.14f+.13f*i);
        for (int k=0; k<3; ++k) p.box(x+(k-1)*H*.07f,y-(k==1 ? H*.02f : 0),H*.12f,H*(k==1 ? .09f : .06f),H*.045f,{1,1,1,.55f});
    }
    p.art(House,W*.1f,ground-H*.1f,H*.26f);
    p.art(Henhouse,W*.89f,ground-H*.1f,H*.28f);
    p.slope(ground-H*.012f,H,{.45f,.7f,.35f,1},{.24f,.46f,.22f,1});
    // The crane
    float beam=H*.075f, x=W/2+float(v.swinging)*unit;
    p.box(W/2,beam,W+4,H*.022f,0,{.95f,.6f,.12f,1});
    for (float bx=H*.03f; bx<W; bx+=H*.07f) p.box(bx,beam,H*.03f,H*.007f,0,{.3f,.17f,.08f,.8f},.9f);

    const Slot::Perch* last=v.dropped ? &v.tower[size_t(v.dropped-1)] : nullptr;
    float fell=last ? t-float(last->at+Slot::dropSeconds) : -1;
    bool crash=last && !last->good && fell>0;
    p.art(Hay,W/2,ground-H*.085f,H*.27f);
    float floor=ground-H*.095f, sway=.004f*float(v.stacked*v.stacked)*std::sin(time*2.3f);
    for (int i=0; i<v.dropped; ++i) {
        const auto& hen=v.tower[size_t(i)];
        float age=t-float(hen.at), land=age-float(Slot::dropSeconds);
        float tx=W/2+float(hen.x)*unit, ty=floor-step*i-size*.4f, y=ty, turn=0, squash=1;
        tx+=sway*H*i*.35f;
        int pose=v.stacked==Slot::towerHens ? int(Proud) : i==v.stacked-1 ? int(Normal) : int(Squawk);
        if (land<0) {
            float part=std::clamp(age/float(Slot::dropSeconds),0.f,1.f);
            y=hang+(ty-hang)*part*part;
            pose=Flying;
        } else squash=1-.32f*std::exp(-land*9)*std::cos(land*26);
        if (crash) {
            // Down they come, the highest first and the farthest.
            float way=hen.good ? (i%2 ? 1.f : -1.f) : last->x>(v.dropped>1 ? v.tower[size_t(v.dropped-2)].x : 0) ? 1.f : -1.f;
            float a=std::max(0.f,fell-(hen.good ? .16f+.05f*(v.dropped-i) : 0));
            tx+=way*H*(.1f+.075f*i)*std::min(a*1.9f,1.5f);
            y=std::min(ground-size*.3f,ty+H*1.5f*a*a-H*.25f*a);
            turn=y<ground-size*.31f ? way*a*8 : way*1.5f;
            squash=1;
            pose=a>0 ? int(Crazy) : pose;
        } else if (v.stacked==Slot::towerHens && land>0) y-=H*.012f*std::abs(std::sin(time*8+i));
        else if (!crash) turn=sway*3;
        p.cut(pose,tx,y+size*.4f*(1-squash),size*(1.5f-.5f*squash),size*squash,turn,skins[size_t(i)%4]);
        if (land>0 && land<.5f && hen.good) for (int s:{-1,1}) p.glow(tx+s*size*(.3f+land),y+size*.4f,H*.01f,H*.006f,H*.025f,{1,.95f,.8f,.7f*(1-land*2)});
        if (land>0 && land<.7f && hen.good && !crash) p.bold(std::to_string(i+1),tx+size*.75f,y-H*.03f*land,H*.07f,0,fade(yellow,std::min(1.f,(.7f-land)*4)),1e6f,pop(land+.03f));
    }
    if (crash && fell<1.6f) p.bold("TIMBER!",W/2,H*.34f,H*.15f,0,fade({1,.45f,.25f,1},std::min(1.f,(1.6f-fell)*3)),W*.9f,slam(fell));
    if (v.hanging || ready) {
        if (ready) x=W/2;
        float rock=ready ? 0 : .22f*std::sin(time*3);
        p.line(x,beam,x,hang-size*.32f,H*.008f,{.35f,.22f,.12f,1});
        p.box(x,beam,H*.055f,H*.035f,H*.01f,{.5f,.25f,.1f,1});
        p.art(Squawk,x,hang,size,rock*.4f,skins[size_t(v.dropped)%4]);
        p.box(x,hang-size*.33f,H*.03f,H*.03f,H*.015f,{.95f,.6f,.12f,1});
    }
    if (v.phase==Phase::Tower) {
        clock(v.left,Slot::towerSeconds);
        p.bold(std::to_string(v.stacked)+" / "+std::to_string(Slot::towerHens),W-H*.2f,H*.2f,H*.085f,0,yellow);
        if (!v.dropped) p.bold("DROP!",W/2,H*.45f,H*.09f,0,yellow,1e6f,1+.07f*std::sin(time*9));
    }
}

void Renderer::SlotScene::choir() {
    float floor=H*.7f, size=std::min(H*.34f,(laneX(1)-laneX(0))*1.05f);
    bool ready=v.phase==Phase::Ready, treat=v.phase==Phase::Treat, all=v.verse==Slot::verses;
    // An opera house, more or less
    p.slope(0,H,{.13f,.04f,.16f,1},{.38f,.1f,.2f,1});
    for (int i=0; i<int(W/(H*.09f))+2; ++i) p.box(i*H*.09f,H*.3f,H*.06f,H*.95f,H*.03f,{.55f,.08f,.13f,.5f+.2f*std::sin(i*1.9f)});
    p.slope(floor-H*.02f,H,{.62f,.37f,.2f,1},{.3f,.15f,.09f,1});
    for (int i=0; i<int(W/(H*.1f))+2; ++i) {                // The curtain above
        p.box(i*H*.1f,H*.02f,H*.11f,H*.14f,H*.055f,{.75f,.12f,.16f,1});
        p.box(i*H*.1f,H*.085f,H*.05f,H*.012f,H*.006f,{1,.8f,.3f,1});
    }
    for (int i=0; i<Slot::lanes; ++i) {
        float x=laneX(i), a=float(v.note);
        bool sings=v.singer==i, bad=sings && v.wrong;
        float open=sings ? std::max(0.f,1-a/float(Slot::noteSeconds)) : 0, tall=sings ? 1+.13f*std::sin(std::min(1.f,a*6)*pi*.5f)*open : 1;
        float hop=all ? std::abs(std::sin(time*8+i))*H*.04f : ready ? 0 : H*.006f*std::abs(std::sin(time*2.6f+i));
        if (sings) {
            // Her own spotlight
            Paint light=bad ? Paint{1,.25f,.15f,.3f} : fade(laneColors[i],.34f);
            p.triangle(x,-H*.05f,x-size*.62f,floor+H*.02f,x+size*.62f,floor+H*.02f,light);
            p.glow(x,floor+H*.01f,size*.8f,H*.02f,H*.05f,fade(light,2));
        }
        p.box(x,floor+H*.045f,size*.86f,H*.1f,H*.015f,blend(laneColors[i],ink,sings ? .0f : .45f));
        p.box(x,floor-H*.002f,size*.95f,H*.022f,H*.011f,blend(laneColors[i],{1,1,1,1},sings ? .5f : .1f));
        p.cut(sings ? int(Squawk) : all ? int(Proud) : int(Normal),x,floor-size*.42f*tall-hop,size*(2-tall),size*tall,sings ? .05f*std::sin(time*40) : 0,skins[size_t(i)]);
        p.text(std::to_string(i+1),x,floor+H*.05f,H*.07f,0,sings ? ink : cream);
        if (sings && !bad) for (int k=0; k<3; ++k) {
            float up=std::min(1.f,a*2.2f)-.1f*k;
            if (up>0) p.art(Note,x+size*(.35f+.16f*k)+H*.01f*std::sin(time*8+k),floor-size*(.75f+.4f*up)-H*.03f*k,H*.075f,.3f*std::sin(time*7+k),fade(laneColors[i],std::min(1.f,open*3)));
        }
        if (bad) p.bold("OUCH!",x,floor-size*1.15f,H*.085f,0,{1,.4f,.3f,1},1e6f,pop(a));
        if (all) p.art(Note,x+size*.4f,floor-size*(.6f+.5f*std::fmod(time+i*.3f,1.f)),H*.06f,.3f*std::sin(time*5+i),fade(laneColors[i],1-std::fmod(time+i*.3f,1.f)));
    }
    if (ready || treat) return;
    int n=Slot::firstNotes+std::min(v.verse,Slot::verses-1);
    for (int i=0; i<n; ++i) {
        float x=W/2+(i-(n-1)*.5f)*H*.07f;
        bool done=all || i<v.sung;
        p.box(x,H*.31f,H*.045f,H*.045f,H*.0225f,{1,1,1,.25f});
        if (done) p.box(x,H*.31f,H*.045f,H*.045f,H*.0225f,yellow);
    }
    p.bold(v.wrong ? "WRONG NOTE!" : all ? "BRAVO!" : v.picking ? "YOUR TURN!" : "LISTEN…",W/2,H*.2f,H*.12f,0,v.wrong ? Paint{1,.45f,.3f,1} : v.picking || all ? yellow : cream,W*.9f,v.picking ? 1+.04f*std::sin(time*8) : 1);
    if (v.picking) clock(v.left,Slot::answerSeconds(n));
}

// The slaughterhouse. The fox has the cleaver, and the hens have seen the exit.
void Renderer::SlotScene::slaughter() {
    bool ready=v.phase==Phase::Ready, treat=v.phase==Phase::Treat;
    float t=float(v.playing)+(treat ? at : 0), floor=H*.75f, unit=H*.15f, size=H*.2f, cx=W/2;
    // Tiles
    p.slope(0,H,{.62f,.74f,.74f,1},{.4f,.52f,.54f,1});
    for (float y=0; y<floor; y+=H*.075f) p.box(cx,y,W+4,H*.004f,0,{1,1,1,.28f});
    for (int i=-int(cx/(H*.1f))-1; i<=int(cx/(H*.1f))+1; ++i) p.box(cx+i*H*.1f,floor/2,H*.004f,floor,0,{1,1,1,.28f});
    // Sausages, of a kind that nobody asks about
    for (int k:{-1,1}) for (int i=0; i<4; ++i) {
        float x=cx+k*H*(.34f+.09f*i), swing=.12f*std::sin(time*1.7f+i);
        if (x>W-H*.32f || x<H*.05f) continue;
        p.line(x,0,x+swing*H*.1f,H*.12f,H*.005f,{.35f,.3f,.3f,1});
        p.box(x+swing*H*.1f,H*.17f,H*.035f,H*.11f,H*.017f,{.72f,.28f,.2f,1},-swing);
        p.box(x+swing*H*.1f-H*.006f,H*.165f,H*.008f,H*.08f,H*.004f,{1,.7f,.6f,.35f},-swing);
    }
    // The way out: sunshine, and a hill
    float door=W-H*.13f;
    p.box(door,floor-H*.2f,H*.27f,H*.43f,H*.02f,{.3f,.22f,.18f,1});
    p.box(door,floor-H*.19f,H*.22f,H*.39f,H*.01f,{.6f,.87f,1,1});
    p.box(door+H*.045f,floor-H*.31f,H*.055f,H*.055f,H*.028f,{1,.93f,.45f,1});
    p.box(door,floor-H*.05f,H*.22f,H*.11f,H*.03f,{.4f,.72f,.33f,1});
    p.glow(door,floor-H*.2f,H*.12f,H*.3f,H*.16f,{1,1,.75f,.22f+.06f*std::sin(time*3)});
    p.box(door,floor-H*.465f,H*.2f,H*.075f,H*.012f,{.05f,.5f,.24f,1});
    p.text("EXIT",door,floor-H*.465f,H*.058f,0,{1,1,1,1});
    // The belt
    p.slope(floor-H*.005f,H,{.27f,.25f,.29f,1},{.12f,.11f,.14f,1});
    p.box(cx,floor+H*.035f,W+4,H*.075f,0,{.17f,.16f,.19f,1});
    for (float x=std::fmod(time*H*.22f,H*.09f)-H*.09f; x<W+H*.1f; x+=H*.09f) p.box(x,floor+H*.035f,H*.012f,H*.07f,0,{.32f,.31f,.36f,1},.25f);

    // The butcher behind the block
    float chop=float(v.chopped), down=chop<0 || ready ? 0 : chop<Slot::chopSeconds ? smooth(chop/float(Slot::chopSeconds)) : 1-smooth((chop-.26f)/.22f);
    float fx=cx-H*.15f, fy=floor-H*.27f-H*.012f*std::abs(std::sin(time*4)), hat=fy-H*.14f;
    p.art(Slot::Fox,fx,fy,H*.3f,.03f*std::sin(time*4)+.08f*down);
    p.box(fx,hat+H*.012f,H*.13f,H*.045f,H*.01f,{1,1,1,1});
    for (int i=-1; i<=1; ++i) p.box(fx+i*H*.045f,hat-H*.03f,H*.075f,H*.08f,H*.037f,{1,1,1,1});
    p.box(cx,floor+H*.03f,unit*1.9f,H*.1f,H*.014f,{.5f,.3f,.17f,1});
    p.box(cx,floor-H*.012f,unit*1.9f,H*.028f,H*.012f,{.82f,.6f,.38f,1});
    for (int i=-2; i<=2; ++i) p.line(cx+i*unit*.3f,floor-H*.018f,cx+i*unit*.3f+H*.018f,floor-H*.008f,H*.004f,{.45f,.27f,.15f,1});

    for (int i=Slot::runners-1; i>=0 && !ready; --i) {
        const auto& hen=v.herd[size_t(i)];
        float x=cx+float(hen.x)*unit, y=floor-H*.018f, dead=hen.hit<0 ? -1 : t-float(hen.hit);
        if (t<hen.at || x>W+size) continue;
        Paint skin=skins[size_t(i)%4];
        if (dead<0) {
            using Gait=Slot::Gait;
            bool still=hen.gait==Gait::Stops && hen.x<=-1.59 && hen.x>=-1.61, sneaks=hen.gait==Gait::Sneaks;
            float step=time*(hen.gait==Gait::Sprints ? 30.f : sneaks ? 9.f : 21.f)+i;
            float hop=still || treat ? 0 : H*(sneaks ? .008f : .02f)*std::abs(std::sin(step));
            p.glow(x,y,size*.35f,H*.004f,H*.018f,{0,0,0,.35f});
            p.art(still ? int(Squawk) : sneaks ? int(Normal) : int(Crazy),x,y-size*.42f-hop,size,.09f*std::sin(step),skin);
            if (sneaks) {
                // Nobody will ever recognize her.
                float my=y-size*.42f-hop;
                p.box(x+size*.13f,my-size*.02f,size*.3f,size*.055f,size*.027f,ink,.06f*std::sin(step));
                p.box(x+size*.13f,my-size*.19f,size*.1f,size*.1f,size*.05f,ink);
                p.box(x+size*.27f,my-size*.19f,size*.1f,size*.1f,size*.05f,ink);
                p.line(x+size*.13f,my-size*.2f,x+size*.27f,my-size*.2f,size*.03f,ink);
            }
            if (still) p.bold("?!",x+size*.1f,y-size*1.15f,H*.07f,0,cream);
            if (hen.x>Slot::chopWidth && hen.x<3.4) p.bold(pick({"BYE!","FREEDOM!","TAXI!","NOT TODAY!","HA HA!"},i*3+int(v.serial)),x,y-size*1.1f,H*.045f,0,yellow);
            continue;
        }
        if (dead>1.9f) continue;
        // She doesn't know it yet, and walks on. Her head has other plans.
        float gone=std::min(1.f,(1.9f-dead)*2.5f), hx=x+dead*H*.3f, bounce=std::abs(std::sin(dead*6.f))*std::exp(-dead*1.4f);
        p.art(Headless,hx,y-size*.42f-H*.015f*std::abs(std::sin(time*24)),size,.12f*std::sin(time*24),fade(skin,gone));
        p.art(LooseHead,x-dead*H*.12f,y-size*.2f-H*.32f*bounce,size*.62f,-dead*7,fade(skin,gone));
        for (int k=0; k<10 && dead<1; ++k) {
            float a=2*pi*scatter(k+i*10,71), far=H*.22f*(1-std::exp(-dead*5))*(.4f+scatter(k,72));
            p.art(Slot::Feather,x+std::cos(a)*far,y-size*.4f+std::sin(a)*far*.8f+dead*dead*H*.12f,H*.05f,dead*7+k,fade(skin,1-dead));
        }
        if (dead<.75f) p.bold("CHOP!",x,y-size*1.35f-H*.05f*dead,H*.085f,0,fade(yellow,std::min(1.f,(.75f-dead)*4)),1e6f,pop(dead+.03f));
    }

    // The cleaver, in front of everybody
    float ky=floor-H*.36f+H*.3f*down, kx=cx+H*.05f*(1-down), tilt=-.5f*(1-down);
    auto part=[&](float along,float across,float w,float h,float round,Paint c) {
        p.box(kx+along*std::cos(tilt)-across*std::sin(tilt),ky+along*std::sin(tilt)+across*std::cos(tilt),w,h,round,c,tilt);
    };
    part(H*.17f,-H*.045f,H*.15f,H*.034f,H*.015f,{.4f,.2f,.1f,1});
    part(0,0,H*.215f,H*.135f,H*.012f,{.38f,.42f,.47f,1});
    part(0,-H*.004f,H*.2f,H*.118f,H*.01f,{.78f,.82f,.87f,1});
    part(0,H*.05f,H*.205f,H*.022f,H*.004f,{.96f,.98f,1,1});
    part(-H*.075f,-H*.035f,H*.022f,H*.022f,H*.011f,{.38f,.42f,.47f,1});
    if (chop>=Slot::chopSeconds && chop<Slot::chopSeconds+.12 && !ready) p.glow(cx,floor-H*.02f,unit*1.5f,H*.01f,H*.05f,{1,1,.9f,.7f});
    if (ready) return;
    // One mark for every hen
    for (int i=0; i<Slot::runners; ++i) {
        const auto& hen=v.herd[size_t(i)];
        float x=cx+(i-(Slot::runners-1)*.5f)*H*.08f, y=H*.065f;
        bool caught=hen.hit>=0 && t>=hen.hit, away=hen.hit<0 && hen.x>=Slot::chopWidth;
        p.box(x,y,H*.066f,H*.066f,H*.033f,caught ? yellow : Paint{.05f,.04f,.07f,.55f});
        p.art(caught ? int(LooseHead) : int(Slot::Hen),x,y,H*.052f,0,{1,1,1,away ? .25f : 1});
    }
    if (v.phase==Phase::Slaughter) {
        if (t<1.6f) p.bold("CHOP!",cx+H*.34f,floor-H*.13f,H*.08f,0,yellow,1e6f,1+.07f*std::sin(time*9));
        if (W>1.5f*H) {
            float bx=H*.13f, by=H*.985f, big=H*.2f;
            p.art(Normal,bx,by-big*.43f,big,.03f*std::sin(time*3));
            bubble(v.hits>=3 ? "Cut! CUT!\n…I meant the scene." : "I’m not here.\nI’m the accountant.",bx+big*.5f,by-big*.35f,H*.032f,1,t-.5f);
        }
    }
}

// The roulette table: the wheel on the left, the chips on the right.
void Renderer::SlotScene::table() {
    namespace rl=roulette;
    p.use(pictures);
    bool rolls=v.phase==Phase::Roll, fresh=!rolls && v.played, win=fresh && v.payout>0;
    p.slope(0,H,{.02f,.2f,.13f,1},{.01f,.09f,.07f,1});
    p.glow(W*.5f,H*.45f,W*.4f,H*.4f,H*.4f,{.1f,.5f,.3f,.3f});
    for (float x:{H*.012f,W-H*.012f}) p.box(x,H/2,H*.024f,H,0,{.36f,.2f,.1f,1});
    for (float y:{H*.012f,H*.988f}) p.box(W/2,y,W,H*.024f,0,{.36f,.2f,.1f,1});
    constexpr Paint red{.8f,.12f,.12f,1}, black{.08f,.07f,.09f,1}, green{.05f,.55f,.28f,1};
    auto tone=[&](int n) { return n<1 || n>36 ? green : rl::red(n) ? red : black; };

    // The wheel
    float R=std::min(H*.36f,W*.215f), cx=W*.025f+R*1.06f, cy=H*.42f, spin=std::fmod(time*.45f,2*pi);
    auto disc=[&](float r,Paint c) { p.box(cx,cy,2*r,2*r,r,c); };
    p.glow(cx,cy+H*.02f,R,R,R*.35f,{0,0,0,.5f});
    disc(R*1.04f,{.28f,.14f,.07f,1});
    disc(R,{.5f,.28f,.13f,1});
    disc(R*.93f,{.25f,.13f,.07f,1});
    disc(R*.83f,{.85f,.68f,.3f,1});
    float half=pi/rl::pockets;
    for (int i=0; i<rl::pockets; ++i) {
        float a=spin+2*half*i-pi/2, far=R*.815f/std::cos(half);
        p.triangle(cx,cy,cx+std::cos(a-half)*far,cy+std::sin(a-half)*far,cx+std::cos(a+half)*far,cy+std::sin(a+half)*far,tone(rl::wheel[size_t(i)]));
    }
    for (int i=0; i<rl::pockets; ++i) {
        float a=spin+2*half*(i+.5f)-pi/2, c=std::cos(a), s=std::sin(a);
        p.line(cx+c*R*.5f,cy+s*R*.5f,cx+c*R*.815f,cy+s*R*.815f,std::max(1.5f,R*.009f),{.9f,.75f,.4f,1});
    }
    for (int i=0; i<rl::pockets; ++i) {
        float a=spin+2*half*i-pi/2;
        p.text(rl::name(rl::wheel[size_t(i)]),cx+std::cos(a)*R*.745f,cy+std::sin(a)*R*.745f,R*.088f,0,{1,1,1,1},1e6f,1,a+pi/2);
    }
    disc(R*.52f,{.85f,.68f,.3f,1});
    disc(R*.505f,{.42f,.22f,.1f,1});
    for (int i=0; i<4; ++i) {
        float a=spin+i*pi/2, c=std::cos(a), s=std::sin(a);
        p.line(cx,cy,cx+c*R*.36f,cy+s*R*.36f,R*.05f,{.9f,.72f,.32f,1});
        p.art(Slot::Egg,cx+c*R*.38f,cy+s*R*.38f,R*.17f,a);
    }
    disc(R*.13f,{.95f,.8f,.42f,1});
    if (v.ballOut>=0) {
        float a=spin+float(v.ball)-pi/2, r=R*(.585f+.295f*float(v.ballOut)), size=R*.075f;
        float bx=cx+std::cos(a)*r, by=cy+std::sin(a)*r;
        p.glow(bx,by+size*.3f,size*.5f,size*.5f,size*.7f,{0,0,0,.6f});
        p.box(bx,by,size,size,size/2,{1,1,1,1});
        p.box(bx-size*.12f,by-size*.14f,size*.4f,size*.4f,size*.2f,{1,1,1,1});
    }
    bool told=v.pocket>=0 && (rolls || at<9);
    float since=rolls ? at-float(Slot::ballStops) : at+float(Slot::rollSeconds-Slot::ballStops);
    if (v.closing>=0) {
        // Everybody hurries.
        float d=R*.74f, beat=1-std::fmod(float(v.closing),1.f);
        bool hot=v.closing<5;
        p.glow(cx,cy,d*.7f,d*.7f,R*.25f,{1,hot ? .4f : .9f,.3f,.5f});
        p.box(cx,cy,d*1.08f,d*1.08f,d*.54f,{1,.9f,.6f,1});
        p.box(cx,cy,d,d,d/2,hot ? red : Paint{.12f,.08f,.16f,1});
        p.bold(std::to_string(int(std::ceil(v.closing))),cx,cy-R*.04f,R*.36f,0,{1,1,1,1},1e6f,1+(hot ? .18f : .06f)*(1-beat));
        p.text("LAST BETS",cx,cy+R*.21f,R*.085f,0,cream);
    } else if (told) {
        float d=R*.74f*pop(since);
        p.glow(cx,cy,d*.7f,d*.7f,R*.25f,{1,.9f,.5f,.5f});
        p.box(cx,cy,d*1.08f,d*1.08f,d*.54f,{1,.9f,.6f,1});
        p.box(cx,cy,d,d,d/2,tone(v.pocket));
        p.bold(rl::name(v.pocket),cx,cy,R*.42f,0,{1,1,1,1},1e6f,pop(since));
    }

    // The table
    float left=cx+R*1.16f, right=W-H*.055f, cw=(right-left)/14, ch=std::min(H*.115f,cw*1.75f), top=H*.075f, chip=std::min(cw*.94f,ch*.74f);
    // Several stacks on one field overlap: side by side on a wide field, else one above the other.
    auto people=[&](int spot) { return int(std::count_if(v.guests.begin(),v.guests.end(),[&](const auto& guest) { return guest.bets[size_t(spot)]>0; })); };
    auto spread=[&](int n,bool wide) { return n<2 ? 0 : chip*std::min(.3f*float(n-1),wide ? .62f : .5f); };
    auto cell=[&](int spot,float x,float y,float w,float h,Paint c,const std::string& words,float size) {
        bool hit=told && rl::wins(spot,v.pocket);
        if (hit) p.glow(x,y,w,h,H*.02f,{1,.85f,.3f,.55f+.35f*std::sin(time*9)});
        p.box(x,y,w-2,h-2,H*.008f,hit ? Paint{1,.85f,.3f,1} : Paint{.75f,.85f,.75f,.65f});
        p.box(x,y,w-(hit ? 8 : 5),h-(hit ? 8 : 5),H*.007f,c);
        // Wide fields keep their words next to the chips.
        bool shares=w>1.2f*h && v.bets[size_t(spot)];
        float taken=shares ? chip*1.05f+spread(people(spot),true) : 0;
        p.text(words,x-taken*.45f,y,size,0,{1,1,1,1},shares ? w-taken-chip*.1f : w*.94f);
    };
    // With accounts of their own, everybody has a color. Otherwise it shows the value.
    constexpr Paint colors[]={{.15f,.45f,.95f,1},{.95f,.45f,.2f,1},{.55f,.25f,.85f,1},{.93f,.72f,.08f,1},{.1f,.68f,.72f,1},{.95f,.4f,.7f,1},{.5f,.5f,.55f,1},{.5f,.75f,.15f,1}};
    static_assert(std::size(colors)==size_t(Slot::guestLimit));
    auto value=[](int amount) { return amount>=5000 ? Paint{.95f,.7f,.1f,1} : amount>=1000 ? Paint{.55f,.25f,.85f,1} : amount>=500 ? Paint{.15f,.45f,.95f,1} : Paint{.95f,.45f,.2f,1}; };
    struct Chip { float x, y; int amount; Paint color; float size; };
    std::vector<Chip> chips;
    auto spot=[&](int n,float x,float y,float w,float h,Paint c,const std::string& words,float size) {
        cell(n,x,y,w,h,c,words,size);
        int amount=v.bets[size_t(n)];
        if (!amount) return;
        float at=w>1.2f*h ? x+w/2-chip*.58f : x;
        if (v.guests.empty()) { chips.push_back({at,y,amount,value(amount),chip}); return; }
        const int all=people(n);
        const bool wide=w>1.2f*h;
        float small=chip*(all>1 ? .8f : 1), far=spread(all,wide);
        int i=0;
        for (const auto& guest:v.guests) if (int own=guest.bets[size_t(n)]) {
            float part=all>1 ? float(i++)/float(all-1) : .5f;
            if (wide) chips.push_back({at+(all>1 ? chip*.1f+far*(part-1) : 0),y,own,colors[guest.color],small});
            else chips.push_back({x+chip*.16f*(all>1 ? 2*part-1 : 0),y+far*(part-.5f),own,colors[guest.color],small});
        }
    };
    float num=std::min(H*.05f,cw*.62f);
    spot(rl::doubleZero,left+cw/2,top+ch*.75f,cw,ch*1.5f,green,"00",num);
    spot(0,left+cw/2,top+ch*2.25f,cw,ch*1.5f,green,"0",num);
    for (int n=1; n<=36; ++n) spot(n,left+cw*(1.5f+(n-1)/3),top+ch*(2.5f-(n-1)%3),cw,ch,tone(n),std::to_string(n),num);
    Paint felt{.03f,.25f,.16f,1};
    for (int i=0; i<3; ++i) spot(rl::Column1+i,left+cw*13.5f,top+ch*(2.5f-i),cw,ch,felt,"2:1",num*.8f);
    float low=ch*.8f, y1=top+ch*3+low*.55f, y2=y1+low*1.04f;
    constexpr const char* dozens[]={"1 – 12","13 – 24","25 – 36"};
    for (int i=0; i<3; ++i) spot(rl::Dozen1+i,left+cw*(3+4*i),y1,cw*4,low,felt,dozens[i],num*.9f);
    struct Side { int spot; const char* words; Paint c; };
    const Side sides[]={{rl::Low,"1 – 18",felt},{rl::Even,"EVEN",felt},{rl::Red,"RED",red},{rl::Black,"BLACK",black},{rl::Odd,"ODD",felt},{rl::High,"19 – 36",felt}};
    for (int i=0; i<6; ++i) spot(sides[i].spot,left+cw*(2+2*i),y2,cw*2,low,sides[i].c,sides[i].words,num*.82f);
    for (const auto& c:chips) {
        float d=c.size;
        p.glow(c.x,c.y+d*.06f,d*.8f,d*.8f,d*.2f,{0,0,0,.6f});
        p.box(c.x,c.y,d,d,d/2,{1,1,1,1});
        p.box(c.x,c.y,d*.9f,d*.9f,d*.45f,c.color);
        p.box(c.x,c.y,d*.68f,d*.68f,d*.34f,{1,1,1,.92f});
        auto words=c.amount<1000 ? std::to_string(c.amount) : std::to_string(c.amount/1000)+(c.amount%1000 ? "."+std::to_string(c.amount%1000/100) : "")+"k";
        p.text(words,c.x,c.y,d*.34f,0,ink,d*.72f);
    }

    // What came before
    float below=y2+low*.5f+H*.055f;
    if (v.pasts) p.text("BEFORE",left,below,H*.028f,-1,muted);
    for (int i=0; i<v.pasts; ++i) {
        float d=H*.047f, x=left+H*.15f+i*d*1.12f;
        if (x+d>right) break;
        p.box(x,below,d,d,d/2,fade({1,1,1,1},i ? .35f : 1));
        p.box(x,below,d*.9f,d*.9f,d*.45f,tone(v.past[size_t(i)]));
        p.text(rl::name(v.past[size_t(i)]),x,below,H*.027f,0,{1,1,1,1});
    }

    // Money along the bottom, and Carmelo is the croupier.
    float line=H*.865f, room=W*.26f;
    if (v.personal) {
        // Who plays, with which color, and who is ready
        int people=int(v.guests.size()), columns=std::max(2,(people+1)/2), rows=people>2 ? 2 : 1;
        float width=(left-H*.02f-W*.03f)/columns, d=H*.05f;
        for (int i=0; i<people; ++i) {
            const auto& guest=v.guests[size_t(i)];
            float x=W*.03f+width*(i%columns), y=rows>1 ? H*(.848f+.078f*(i/columns)) : H*.885f;
            bool won=guest.payout && at<8 && !v.total;
            p.box(x+d/2,y,d,d,d/2,{1,1,1,1});
            p.box(x+d/2,y,d*.88f,d*.88f,d*.44f,colors[guest.color]);
            if (guest.ready) {                      // A tick
                p.line(x+d*.28f,y+d*.02f,x+d*.44f,y+d*.2f,d*.12f,{1,1,1,1});
                p.line(x+d*.44f,y+d*.2f,x+d*.74f,y-d*.2f,d*.12f,{1,1,1,1});
            }
            p.text(guest.name,x+d*1.2f,y-H*.015f,H*.03f,-1,cream,width-d*1.35f);
            p.text(won ? "+ "+Slot::credits(guest.payout) : guest.total ? Slot::credits(guest.total) : "–",x+d*1.2f,y+H*.018f,H*.03f,-1,won ? yellow : guest.total ? gold : muted,width-d*1.35f);
        }
        if (!people) p.text("EVERYBODY CAN PLAY",W*.035f,line+H*.03f,H*.04f,-1,muted,left-W*.05f);
    } else {
        p.text("CREDIT",W*.035f,line,H*.034f,-1,muted,room);
        p.text(Slot::credits(v.credit),W*.035f,line+H*.065f,H*.066f,-1,gold,room);
        p.text("BET",cx+R*.35f,line,H*.034f,-1,muted);
        p.text(v.total ? Slot::credits(v.total) : "–",cx+R*.35f,line+H*.065f,H*.066f,-1,cream,left-cx-R*.35f-H*.03f);
    }
    float big=H*.27f, bx=W-H*.17f, floor=H*.965f, hop=win && at<5 ? H*.03f*std::abs(std::sin(at*7)) : H*.004f*std::sin(time*2.5f);
    p.glow(bx,floor-H*.01f,big*.35f,H*.004f,H*.025f,{0,0,0,.5f});
    p.art(win && at<5 ? int(Proud) : rolls ? int(Squawk) : int(Normal),bx,floor-big*.43f-hop,big,rolls ? .04f*std::sin(time*11) : .02f*std::sin(time*2));
    p.box(bx,floor-big*.2f,big*.075f,big*.075f,big*.01f,{.75f,.08f,.1f,1},pi/4);  // A bow tie
    for (int k:{-1,1}) p.triangle(bx,floor-big*.2f,bx+k*big*.15f,floor-big*.27f,bx+k*big*.15f,floor-big*.13f,{.75f,.08f,.1f,1});
    const char* words=nullptr;
    int n=int(v.serial);
    if (rolls) words=at<3 ? pick({"Rien ne va plus.\nThat’s French.","Round it goes.\nI feel sick.","Is that an egg?\nIT’S AN EGG?!"},n) : v.pocket<0 ? pick({"No more bets!\nNo more corn!","I can’t look.","Come on, zero…\nI mean, good luck!"},n) : nullptr;
    else if (fresh && at<7) words=win ? pick({"We’re rich!\nWell, you are.","Who let\nyou in here?","Tip the croupier.\nHe takes corn."},n) : pick({"The house wins.\nI live there.","So close.\nNot really.","It’s chicken feed.\nLet it go."},n);
    else if (v.closing>=0) words=v.closing>5 ? "Last bets!\nAnyone? Anyone?" : "Quick, quick!\nI mean: cluck!";
    else { if (std::fmod(v.time,11.)<6) words=v.total ? "Interesting.\nVery brave." : pick({"Place your bets!\nOr your eggs.","Red or black?\nI’m more of a white.","I studied law\nfor this."},int(v.time/11)); }
    bubble(words,bx-big*.5f,floor-big*.36f,H*.034f,-1,rolls ? (at<3 ? at : at-3) : fresh && at<7 ? at : v.closing>=0 ? float(v.closing>5 ? Slot::lastBetsSeconds-v.closing : 5-v.closing) : float(std::fmod(v.time,11.)));
    if (win && at<5.5f && !v.total) {
        confetti(at,v.payout>=20000 ? 120 : 70,false);
        float x=(left+right)/2, y=top+ch*1.7f;
        p.box(x,y-H*.02f,(right-left)*.98f*pop(at),H*.29f*pop(at),H*.03f,{.02f,.06f,.04f,.88f});
        std::vector<const Slot::Guest*> winners;
        for (const auto& guest:v.guests) if (guest.payout) winners.push_back(&guest);
        if (winners.size()<2) {
            p.bold(winners.empty() ? "YOU WIN" : winners[0]->name+" WINS",x,y-H*.1f,H*.06f,0,cream,(right-left)*.9f,pop(at));
            p.bold(Slot::credits(v.payout),x,y+H*.02f,H*.15f,0,yellow,(right-left)*.95f,pop(at-.15f));
        } else {
            // The luckiest four
            std::stable_sort(winners.begin(),winners.end(),[](auto* a,auto* b) { return a->payout>b->payout; });
            int n=int(std::min<size_t>(winners.size(),4));
            float each=H*.25f/n, size=std::min(each*.72f,H*.085f);
            for (int i=0; i<n; ++i) {
                float row=y-H*.02f+each*(i-(n-1)*.5f), show=pop(at-.12f*i);
                p.box(left+(right-left)*.07f,row,size*.7f*show,size*.7f*show,size*.35f*show,colors[winners[size_t(i)]->color]);
                p.bold(winners[size_t(i)]->name,left+(right-left)*.12f,row,size,-1,cream,(right-left)*.42f,show);
                p.bold(Slot::credits(winners[size_t(i)]->payout),right-(right-left)*.05f,row,size,1,yellow,(right-left)*.36f,show);
            }
        }
    }
    // The message sits under the history, left of Carmelo.
    float free=bx-big*.5f-left;
    p.text(v.message,left,H*.945f,H*.045f,-1,win || rolls ? yellow : cream,free);
}

// Letters of solid gold
void Renderer::SlotScene::treasure(const std::string& words,float x,float y,float size,float zoom,float room,float angle) {
    if (zoom<=0) return;
    float d=size*.014f*zoom;
    for (int k=6; k>0; --k) p.text(words,x+d*.35f*k,y+d*k,size,0,blend({.75f,.36f,.05f,1},{.28f,.1f,.04f,1},k/6.f),room,zoom,angle);
    p.text(words,x-d*.6f,y-d*1.1f,size,0,{1,.98f,.8f,1},room,zoom,angle);
    p.text(words,x,y,size,0,{1,.8f,.16f,1},room,zoom,angle);
}

// One rocket: it climbs for a moment and bursts.
void Renderer::SlotScene::rocket(float x,float y,float age,int seed) {
    constexpr float climb=.45f;
    constexpr Paint colors[]={{1,.8f,.2f,1},{1,.35f,.3f,1},{.4f,.8f,1,1},{.55f,1,.5f,1},{1,.5f,.95f,1},{1,1,.9f,1}};
    if (age<0 || age>2.1f) return;
    Paint c=colors[size_t(scatter(seed,41)*5.99f)], other=colors[size_t(scatter(seed,42)*5.99f)];
    if (age<climb) {
        float part=age/climb, ry=H*1.05f+(y-H*1.05f)*(1-(1-part)*(1-part));
        p.line(x,ry,x,ry+H*.07f*(1-part)+4,H*.006f,{1,.9f,.6f,.8f});
        return;
    }
    float a=age-climb, far=H*(.17f+.1f*scatter(seed,43))*(1-std::exp(-a*3.6f)), left=std::max(0.f,1-a/1.6f);
    if (a<.18f) p.glow(x,y,H*.02f,H*.02f,H*.3f*(1-a*3),{1,1,.9f,.7f*(1-a/.18f)});
    int sparks=22+int(8*scatter(seed,44));
    for (int i=0; i<sparks; ++i) {
        float w=2*pi*i/sparks+scatter(seed,45)*3, reach=far*(i%2 ? 1 : .62f);
        float sx=x+std::cos(w)*reach, sy=y+std::sin(w)*reach+H*.09f*a*a, dot=H*.011f*(.35f+.65f*left);
        Paint tone=fade(i%2 ? c : other,left*(.75f+.25f*std::sin(time*40+i*5)));
        p.line(x+std::cos(w)*reach*.86f,y+std::sin(w)*reach*.86f+H*.07f*a*a,sx,sy,dot*.6f,fade(tone,.45f));
        p.box(sx,sy,dot,dot,dot/2,tone);
    }
}

// "YOU", as large as a house, with the crown on top
void Renderer::SlotScene::monarch(float x,float y,float size,float drop,float zoom) {
    p.glow(x,y,size*1.5f,size*.6f,size*.7f,{1,.75f,.2f,.35f+.3f*v.beat});
    treasure("YOU",x,y,size,zoom,1e6f);
    p.use(pictures);
    float crown=size*.86f*zoom, rest=y-size*.36f*zoom-crown*.36f;
    p.glow(x,rest+(drop-1)*H,crown*.6f,crown*.4f,crown*.5f,{1,.9f,.45f,.45f});
    p.art(Crown,x,rest+(drop-1)*H,crown,drop<1 ? .14f*std::sin(time*3)*(1-drop) : .035f*std::sin(time*3.1f));
    // It sparkles.
    for (int i=0; i<5; ++i) {
        float a=std::fmod(time*.9f+scatter(i,51),1.f), s=crown*.2f*std::sin(a*pi);
        p.art(Star,x+crown*(scatter(i+int(time*.9f+scatter(i,51))*5,52)-.5f)*.9f,rest+(drop-1)*H+crown*(.3f*scatter(i,53)-.25f),s,time*2);
    }
}

// The whole henhouse has come to see it.
void Renderer::SlotScene::audience(float top,float joy) {
    constexpr const char* signs[]={"YOU!","LEGEND","No. 1","QUEEN","KING","WOW","BOK!","CHAMP"};
    float size=H*.15f;
    int n=int(W/(size*.62f))+3;
    for (int row=0; row<3; ++row) for (int i=0; i<n; ++i) {
        int k=row*50+i;
        float x=(i-.7f+.5f*(row%2))*size*.62f, ground=top+size*(.62f+.5f*row);
        float hop=(.25f+.75f*v.beat)*joy*size*(.12f+.2f*scatter(k,61))*std::abs(std::sin(time*(6+2*scatter(k,62))+k));
        if (k%7==3) {
            float tilt=.16f*std::sin(time*4+k), sx=x+std::sin(tilt)*size*.75f, sy=ground-hop-size*1.02f;
            p.line(x,ground-hop-size*.3f,sx,sy,size*.05f,{.62f,.42f,.27f,1});
            p.box(sx,sy,size*.92f,size*.4f,size*.06f,{1,.98f,.9f,1},tilt);
            p.text(signs[size_t(k/7)%8],sx,sy,size*.24f,0,{.55f,.08f,.3f,1},1e6f,1,tilt);
            p.use(pictures);
        }
        p.art(k%3==0 ? int(Slot::Hen) : k%3==1 ? int(Crazy) : int(Proud),x,ground-size*.42f-hop,size*(k%3 ? 1 : .85f),.1f*std::sin(time*7+k),skins[size_t(k*7%4)]);
    }
}

// The biggest winner of all time, in five acts, as long as the song plays.
void Renderer::SlotScene::winner() {
    p.use(pictures);
    const float song=float(std::max(1.,v.song)), beat=v.beat;
    constexpr float from[]={0,.1f,.34f,.52f,.7f};
    const int act=Slot::winnerAct(at/song);
    const float t=at-from[act]*song, whole=((act<4 ? from[act+1] : 1.f)-from[act])*song;
    const char* title="CHICKEN KING CHAMPION QUEEN";

    constexpr Paint skies[][2]={{{.02f,.01f,.05f,1},{.12f,.03f,.16f,1}},{{.23f,.02f,.3f,1},{.78f,.16f,.3f,1}},{{.02f,.04f,.2f,1},{.2f,.3f,.75f,1}},
                                {{.72f,.12f,.08f,1},{1,.62f,.12f,1}},{{.16f,.02f,.32f,1},{.95f,.42f,.12f,1}}};
    p.slope(0,H,blend(skies[act][0],{1,.8f,.4f,1},.12f*beat),blend(skies[act][1],{1,.9f,.5f,1},.2f*beat));

    if (act==0) {
        // Darkness, searchlights, and a drum roll
        for (int i=0; i<4; ++i) {
            float base=W*(.08f+.28f*i), a=-pi/2+.5f*std::sin(time*1.4f+i*1.7f), wide=.075f, far=H*1.5f;
            p.triangle(base,H*1.02f,base+std::cos(a-wide)*far,H*1.02f+std::sin(a-wide)*far,base+std::cos(a+wide)*far,H*1.02f+std::sin(a+wide)*far,{1,.95f,.75f,.17f+.12f*beat});
        }
        audience(H*.76f,.5f);
        p.slope(H*.6f,H,{.02f,.01f,.05f,.1f},{.02f,.01f,.05f,.75f});
        treasure("MAKE WAY!",W/2,H*.32f,H*.24f,slam(t-.1f)*(1+.05f*beat),W*.94f);
        p.bold("HERE COMES THE CROWN",W/2,H*.52f,H*.075f,0,cream,W*.9f,slam(t-whole*.45f));
    } else if (act==1) {
        // The coronation
        rays(W/2,H*.47f,.35f,{1,.85f,.35f,.13f+.14f*beat});
        float floor=H*.7f;
        p.slope(floor,H,{.36f,.12f,.14f,1},{.2f,.05f,.1f,1});
        p.triangle(W/2-H*.2f,floor,W/2+H*.2f,floor,W/2+H*.62f,H,{.85f,.07f,.12f,1});
        p.triangle(W/2-H*.2f,floor,W/2+H*.62f,H,W/2-H*.62f,H,{.85f,.07f,.12f,1});
        for (int s:{-1,1}) p.line(W/2+s*H*.2f,floor,W/2+s*H*.62f,H,H*.014f,{1,.8f,.25f,1});
        // Everybody bows.
        for (int s:{-1,1}) for (int i=0; i<4; ++i) {
            float size=H*(.17f+.045f*i), x=W/2+s*(H*(.36f+.15f*i)+size*.1f), ground=floor+H*(.04f+.075f*i);
            float bow=smooth((t-1.3f-.12f*i)/.4f)*(.65f+.35f*std::cos((t-.12f*i)*4));
            if (x<-size || x>W+size) continue;
            p.cut((i+(s>0))%2 ? int(Normal) : int(Slot::Hen),x,ground-size*(.42f-.1f*bow),size*float(-s),size,-s*.75f*bow,skins[size_t(i)]);
        }
        float drop=smooth(t/1.25f), hit=t-1.25f;
        monarch(W/2,H*.6f,H*.3f,drop*drop,1+(hit>0 ? .12f*std::exp(-hit*7)*std::cos(hit*30) : 0)+.03f*beat);
        if (hit>0 && hit<.9f) for (int i=0; i<28; ++i) {
            float a=2*pi*i/28, far=H*(.18f+.75f*(1-std::exp(-hit*3)));
            p.art(Star,W/2+std::cos(a)*far,H*.42f+std::sin(a)*far*.7f,H*.06f*(1-hit/.9f),hit*8+i);
        }
        // The title, in two strokes
        for (int i=0; i<2; ++i) if (float a=hit-.15f-.5f*i; a>0)
            treasure(i ? "CHAMPION QUEEN" : "CHICKEN KING",W/2,H*(.085f+.125f*i),H*.125f,slam(a)*(1+.03f*beat),W*.92f);
    } else if (act==2) {
        // Higher and higher
        for (int i=0; i<70; ++i) {
            float y=std::fmod(scatter(i,71)*H*1.1f+t*H*(.12f+.5f*scatter(i,72)),H*1.1f)-H*.05f, s=H*(.004f+.007f*scatter(i,73));
            p.box(W*scatter(i,74),y,s,s*(1+2.5f*scatter(i,72)),s/2,{1,1,.9f,.5f+.5f*std::sin(time*5+i)});
        }
        rays(W/2,H*.4f,.2f,{.6f,.8f,1,.07f+.1f*beat});
        float r=H*.62f, x=W/2, y=H*1.28f-H*.06f*smooth(t/whole);
        p.glow(x,y,r*1.5f,r*1.5f,r*.55f,{.4f,.75f,1,.5f});
        p.box(x,y,r*2,r*2,r,{.12f,.45f,.85f,1});
        p.box(x-r*.03f,y-r*.03f,r*1.9f,r*1.9f,r*.95f,{.17f,.55f,.93f,1});
        for (int i=0; i<11; ++i) {
            // The continents turn past.
            float a=std::fmod(i*2*pi/11+t*.55f,2*pi)-pi, lift=.7f+.2f*scatter(i,75);
            if (std::abs(a)>1.25f) continue;
            float wide=r*(.24f+.2f*scatter(i,76))*std::cos(a*.9f);
            p.box(x+std::sin(a)*r*lift,y-std::cos(a)*r*lift,wide,r*.17f,r*.08f,{.36f,.75f,.36f,1},a);
        }
        for (int i=0; i<5; ++i) {
            float a=-pi/2+(i-2)*.31f, far=r*1.03f;
            if (i==2) continue;
            float s=H*.13f;
            p.art(i%2 ? int(Church) : int(House),x+std::cos(a)*far,y+std::sin(a)*far-s*.25f,s,a+pi/2);
        }
        for (int i=0; i<6; ++i) {                           // Flying fans circle around
            float a=time*.9f+i*pi/3, depth=std::sin(a);
            if (depth<0) p.cut(Flying,x+std::cos(a)*H*.72f,H*.47f+depth*H*.1f,H*.12f*(std::sin(a)>0 ? 1.f : -1.f),H*.12f,.2f*std::sin(time*6+i),skins[size_t(i)%4]);
        }
        monarch(x,H*.51f,H*.29f,1,(1+.05f*beat)*pop(t+.05f));
        for (int i=0; i<6; ++i) {
            float a=time*.9f+i*pi/3, depth=std::sin(a);
            if (depth>=0) p.cut(Flying,x+std::cos(a)*H*.72f,H*.47f+depth*H*.1f,H*.17f,H*.17f,.2f*std::sin(time*6+i),skins[size_t(i)%4]);
        }
        treasure("TOP OF THE WORLD!",W/2,H*.1f,H*.12f,slam(t-.15f),W*.92f);
        p.bold(title,W/2,H*.93f,H*.062f,0,cream,W*.92f);
    } else if (act==3) {
        // The papers know already.
        rays(W/2,H*.5f,-.8f,{1,1,.7f,.14f+.16f*beat});
        for (int i=0; i<12; ++i) {
            float x=std::fmod(i*H*.24f+t*H*.55f,W+H*.4f)-H*.2f, hop=std::abs(std::sin(time*11+i));
            p.art(i%3 ? int(Crazy) : int(Slot::Hen),x,H*(.93f-.05f*hop),H*.2f,.1f*std::sin(time*11+i),skins[size_t(i)%4]);
        }
        float in=smooth(t/.7f), zoom=.05f+.95f*in, a=-.07f+(1-in)*11, w=H*1.02f*zoom, h=H*.62f*zoom, x=W/2, y=H*.52f+H*.012f*std::sin(time*3), c=std::cos(a), s=std::sin(a);
        auto on=[&](float dx,float dy) { return std::pair{x+(dx*c-dy*s)*zoom,y+(dx*s+dy*c)*zoom}; };
        p.glow(x+H*.02f,y+H*.03f,w*.8f,h*.7f,H*.12f,{.2f,.02f,.02f,.55f});
        p.box(x,y,w,h,H*.006f,{.98f,.95f,.86f,1},a);
        auto print=[&](const std::string& words,float dx,float dy,float size,float room) { auto [px,py]=on(dx,dy); p.text(words,px,py,size,0,ink,room,zoom,a); };
        print("THE DAILY CLUCK",0,-H*.255f,H*.055f,H*.95f);
        for (float dy:{-.292f,-.218f}) { auto [px,py]=on(0,H*dy); p.box(px,py,w*.94f,H*.004f*zoom,0,ink,a); }
        print("ALL HAIL THE CHICKEN KING",0,-H*.163f,H*.066f,H*.94f);
        print("CHAMPION QUEEN!",0,-H*.082f,H*.094f,H*.94f);
        auto [ix,iy]=on(-H*.24f,H*.125f);
        p.use(pictures);
        p.box(ix,iy,H*.44f*zoom,H*.28f*zoom,H*.004f,{.99f,.8f,.3f,1},a);
        p.art(Crown,ix,iy,H*.26f*zoom,a+.05f*std::sin(time*4));
        for (int i=0; i<5; ++i) {                           // Small print
            auto [lx,ly]=on(H*.25f-(i==4 ? H*.06f : 0),H*(.075f+.042f*i));
            p.box(lx,ly,H*(i==4 ? .3f : .42f)*zoom,H*.013f*zoom,H*.004f,{.45f,.4f,.38f,.8f},a);
        }
        print("GREATEST WIN OF ALL TIME",H*.25f,H*.022f,H*.031f,H*.44f);
        bool second=t>whole*.52f;
        treasure(second ? "SUPREME!" : "UNSTOPPABLE!",W/2,H*.1f,H*.15f,second ? slam(t-whole*.52f) : slam(t-.75f),W*.92f);
    } else {
        // Everything at once
        rays(W/2,H*.43f,.6f,{1,.85f,.3f,.17f+.2f*beat});
        rays(W/2,H*.43f,-.4f,{1,.5f,.8f,.1f+.1f*beat});
        for (int i=0; i<46; ++i) {                          // It rains golden eggs.
            float a=t*(.28f+.2f*scatter(i,81))+scatter(i,82), part=a-std::floor(a), s=H*(.05f+.05f*scatter(i,83));
            if (t<part/(.28f+.2f*scatter(i,81))) continue;
            p.art(i%3==0 ? int(GoldenEgg) : i%3==1 ? int(Star) : int(Crown),W*scatter(i+int(a)*46,84),(H+2*s)*part-s,s,a*9*(i%2 ? 1 : -1));
        }
        monarch(W/2,H*.485f,H*.3f,1,(1+.09f*beat)*pop(t+.05f));
        audience(H*.77f,1);
        treasure(t<whole*.5f ? "GREATEST EVER!" : "LONG LIVE",W/2,H*.08f,H*.115f,slam(t<whole*.5f ? t-.1f : t-whole*.5f),W*.92f);
        p.glow(W/2,H*.695f,std::min(W*.7f,H*1.2f),H*.05f,H*.09f,{.12f,.01f,.16f,.8f});
        treasure(title,W/2,H*.695f,H*.095f,1+.03f*beat,W*.95f);
    }
    p.use(pictures);
    // Fireworks from the coronation on, more of them all the time, and one for every cheer
    if (act) {
        float every=act==4 ? .22f : act==3 ? .5f : .42f;
        int now=int(at/every);
        for (int k=std::max(0,now-int(2.1f/every)); k<=now; ++k) if (k*every>=from[1]*song+1)
            rocket(W*(k%2 ? .04f+.3f*scatter(k,91) : .96f-.3f*scatter(k,91)),H*(.12f+.38f*scatter(k,92)),at-k*every,k);
    }
    for (int i=0; i<Slot::cheers; ++i) if (float age=float(v.cheered[size_t(i)]); age>=0)
        rocket(W*(.08f+.84f*scatter(i*13+int((at-age)*20),93)),H*(.1f+.35f*scatter(i+int((at-age)*20),94)),age,i*7+int((at-age)*20));
    // Paper strips fall all the time.
    constexpr Paint strips[]={{1,.82f,.2f,1},{1,.35f,.4f,1},{.4f,.85f,1,1},{.6f,1,.5f,1},{1,.6f,.95f,1},{1,1,1,1}};
    if (act) for (int i=0; i<(act==4 ? 150 : 90); ++i) {
        float speed=.16f+.2f*scatter(i,95), a=(at-from[1]*song-1.25f)*speed-scatter(i,96)*.8f, part=a-std::floor(a);
        if (a<0) continue;
        float s=H*(.012f+.012f*scatter(i,97)), turn=time*(3+4*scatter(i,98))+i;
        p.box(W*scatter(i,99)+H*.04f*std::sin(time*2+i),H*1.06f*part-H*.03f,s*1.6f,std::max(1.5f,s*std::abs(std::cos(turn))),0,strips[i%6],turn*.4f);
    }
    // Every act starts with a flash, and the lights go out with the last note.
    if (act && t<.35f) p.box(W/2,H/2,W+4,H+4,0,{1,.98f,.88f,1-t/.35f});
    if (float left=song+.4f-at; left<1.5f) p.box(W/2,H/2,W+4,H+4,0,{.02f,.01f,.04f,smooth(1-left/1.5f)});
}

// Only what it is worth.
void Renderer::SlotScene::worth() {
    p.use(pictures);
    p.slope(0,H,{.05f,.01f,.1f,1},{.28f,.07f,.2f,1});
    rays(W/2,H*.5f,.3f,{1,.8f,.3f,.1f*smooth(at*2)});
    p.glow(W/2,H*.5f,H*.5f,H*.1f,H*.4f,{1,.7f,.2f,.35f*smooth(at*2)});
    confetti(at,70,false);
    treasure(Slot::credits(v.prize),W/2,H*.5f,H*.27f,slam(at-.1f),W*.92f);
}

// The player's new body: Carmelo in a cape, with a corn cob for a scepter. The crown falls
// from the sky until `drop` is 1, and then it burns.
void Renderer::SlotScene::sovereign(float x,float y,float size,float drop,float burn,float angle) {
    const float c=std::cos(angle), s=std::sin(angle), sway=.03f*std::sin(time*2.3f);
    auto on=[&](float dx,float dy) { return std::pair{x+(dx*c-dy*s)*size,y+(dx*s+dy*c)*size}; };
    auto cloth=[&](float ax,float ay,float bx,float by,float dx,float dy,Paint tone) {
        auto [x1,y1]=on(ax,ay); auto [x2,y2]=on(bx,by); auto [x3,y3]=on(dx,dy);
        p.triangle(x1,y1,x2,y2,x3,y3,tone);
    };
    p.use(pictures);
    p.glow(x,y,size*.35f,size*.4f,size*.45f,{1,.72f,.2f,.30f+.25f*v.beat});
    // The cape, with a hem of gold
    constexpr Paint red{.72f,.03f,.09f,1}, deep{.45f,.01f,.07f,1}, hem{1,.8f,.25f,1};
    for (int layer=0; layer<2; ++layer) {
        float o=layer ? 0 : .022f;
        cloth(-.12f-o,-.12f-o,.16f+o,-.12f-o,-.47f-o+sway,.44f+o,layer ? red : hem);
        cloth(.16f+o,-.12f-o,-.47f-o+sway,.44f+o,.50f+o+sway,.44f+o,layer ? red : hem);
    }
    cloth(.02f,-.05f,-.20f+sway,.44f,.02f+sway,.44f,deep);
    cloth(.02f,-.05f,.22f+sway,.44f,.36f+sway,.44f,deep);
    { auto [sx,sy]=on(.40f,-.27f); p.art(Slot::Corn,sx,sy,size*.30f,angle+.35f+sway*2); }
    p.art(Proud,x,y,size,angle);
    const float crown=size*.40f, fall=(1-drop)*H*1.1f, tip=drop<1 ? .25f*std::sin(time*5)*(1-drop) : 0;
    const auto head=on(.03f,-.455f);
    const float kx=head.first, ky=head.second;
    if (burn>0) {
        paint([&](Space& space) {
            space.flame(2*kx/W-1,1-2*(ky-fall-crown*.62f)/H,crown*1.05f/W*2*.62f,crown*1.45f/H,time,.13f,burn*(1+.25f*v.beat),r().textures[2]);
        });
        p.glow(kx,ky-fall-crown*.1f,crown*.5f,crown*.3f,crown*.8f,{1,.45f,.08f,.32f*burn});
    }
    p.art(Crown,kx,ky-fall,crown,angle+tip);
    if (burn>0) paint([&](Space& space) {               // Some of it burns in front.
        space.flame(2*kx/W-1,1-2*(ky-fall+crown*.02f)/H,crown*.95f/W,crown*.62f/H,time*1.1f,.57f,burn*.62f,r().textures[2]);
    });
}

// The sky, below everything that comes after it.
template<class Draw> void Renderer::SlotScene::paint(const Draw& draw) {
    p.flush();
    draw(*r().space);
    glUseProgram(r().slotProgram);
    glBindVertexArray(r().slotArray);
    glBindBuffer(GL_ARRAY_BUFFER,r().slotBuffer);
    p.use(pictures);
}

// Letters of gold that burn
void Renderer::SlotScene::burning(const std::string& words,float y,float size,float zoom,float room) {
    if (zoom<=0) return;
    float wide=std::min(p.measure(words,size),room)*zoom;
    p.glow(W/2,y,wide*.9f,size*.5f*zoom,size*.8f,{1,.35f,.05f,.35f+.2f*v.beat});
    paint([&](Space& space) {
        int n=std::max(2,int(wide/(size*.95f)));
        for (int i=0; i<n; ++i) {
            float x=W/2+wide*((i+.5f)/n-.5f);
            space.flame(2*x/W-1,1-2*(y-size*.52f*zoom)/H,size*1.05f*zoom/W,size*1.25f*zoom/H,time,.31f*i+.2f,.85f+.3f*v.beat,r().textures[2]);
        }
    });
    treasure(words,W/2,y,size,zoom,room);
    p.use(pictures);
}

// The Supreme Galactic Chicken Emperor: from a glacier in the Alps to the end of all universes.
// What happens when is up to the song, see triumph.hpp.
void Renderer::SlotScene::emperor() {
    using triumph::Act;
    const auto& s=triumph::score(v.anthem);
    const float t=float(v.music), beat=v.beat, aspect=W/H;
    const Act act=triumph::actAt(s,v.music);
    auto mixed=[](double a,double b,double k) { return a+(b-a)*std::clamp(k,0.,1.); };
    auto ease=[](double k) { k=std::clamp(k,0.,1.); return k*k*(3-2*k); };
    auto flash=[&](float since,float strength=1,float length=.4f) {
        if (since>=0 && since<length) p.box(W/2,H/2,W+4,H+4,0,{1,.97f,.86f,strength*(1-since/length)});
    };
    auto hymn=[&](float y) {
        // The words of the verse, like at the end of a film
        const auto* line=triumph::lineAt(s,v.music);
        if (!line) return;
        float age=t-float(line->at), size=H*.075f;
        p.glow(W/2,y,std::min(p.measure(line->words,size)*.8f,W*.8f),H*.01f,H*.11f,{0,0,.02f,.42f*smooth(age*4)});
        treasure(line->words,W/2,y,size,.94f+.06f*smooth(age*3)+.02f*beat,W*.92f);
        p.use(pictures);
    };
    p.use(pictures);

    if (act==Act::Reveal) {
        nest();
        // Its light swallows everything.
        float left=-t, grow=smooth((.9f-left)/.9f);
        p.use(pictures);
        p.glow(W/2,H*.62f,H*.1f,H*.1f,H*(.05f+2.2f*grow),{1,.95f,.75f,grow});
        p.box(W/2,H/2,W+4,H+4,0,{1,.98f,.9f,smooth((.35f-left)/.35f)});
        return;
    }
    if (act==Act::Earth || act==Act::Space) {
        const double q=(t-s.space)/(s.supreme-s.space), a=std::clamp(t/s.space,0.,1.);
        // The height as a power of ten, in radii of the Earth
        double power=mixed(-2.25,.40,.32*a+.68*ease(a));
        if (q>0) power=q<.5 ? mixed(.40,1.15,.8*q/.5+.2*ease(q/.5)) : q<.64 ? mixed(1.15,4.42,(q-.5)/.14) : mixed(4.42,6.1,(q-.64)/.36);
        Space::Sky sky;
        const double height=std::pow(10.,power), away=ease((power+1.4)/1.8);
        sky.camera={height,.36*away,-.10*away+.03*std::max(0.,q),1.10*(1-ease((power+2.25)/2.35)),.55*(1-ease((power+2.2)/2.2))};
        sky.clouds=float(ease((power+1.35)/.9));
        sky.stars=float(.35+.65*ease(q*3));
        sky.time=t;
        sky.sun={-.704f,-.371f,-.606f};
        if (power>2) {
            // It is behind us at first.
            double x=-.704*23500, y=-.371*23500, z=height-.606*23500, n=std::sqrt(x*x+y*y+z*z);
            sky.sun={float(x/n),float(y/n),float(z/n)};
            sky.glare=float(ease((power-3.9)/.5)*(1.25-.55*ease((power-4.8)/1.2)));
        } else if (height>3) sky.moon={-1.02f,-.55f,float(height-3.5),.44f};
        sky.streaks=float(ease((q-.74)/.2));
        sky.streaked=float(t*1.4);
        paint([&](Space& space) { space.draw(sky,aspect); });
        if (q>.18 && q<.62) {
            // Somebody else is up here.
            float fly=float((q-.18)/.44), size=H*.11f;
            p.cut(Flying,W*(-.05f+1.1f*fly),H*(.30f-.10f*fly)+H*.012f*std::sin(time*5),size,size,-.12f+.1f*std::sin(time*3));
        }
        if (act==Act::Earth) flash(t,1,.7f);
        hymn(H*.88f);
    } else if (act==Act::Emperor) {
        const float e=t-float(s.supreme), out=1-std::exp(-e*2.2f), landed=t-float(s.crowned);
        Space::Cosmos sky;
        sky.time=t; sky.beat=beat;
        sky.galaxy=1;
        sky.size=1.35f+7*std::exp(-e*3.2f);
        sky.tilt=.25f+.72f*out;
        sky.spin=.5f+.10f*e+.5f*std::exp(-e*2);
        sky.fromX=float(mixed(.5,.5,out)); sky.fromY=float(mixed(.69,.5,out));
        sky.y=.12f*out;
        paint([&](Space& space) { space.draw(sky,aspect); });
        rays(W/2,H*.5f,.25f,{1,.8f,.35f,(.05f+.09f*beat)*out});
        float rise=smooth((e-.15f)/.9f), size=H*.66f*(1+.03f*beat), drop=smooth(1+landed/.55f);
        sovereign(W/2,H*(1.45f-.90f*rise),size,drop*drop,smooth(landed*3),.03f*std::sin(time*2.6f));
        if (landed>0 && landed<.9f) for (int i=0; i<28; ++i) {
            float a=2*pi*i/28, far=H*(.12f+.85f*(1-std::exp(-landed*3)));
            p.art(Star,W/2+std::cos(a)*far,H*.24f+std::sin(a)*far*.7f,H*.06f*(1-landed/.9f),landed*8+i);
        }
        if (landed<.35f || !s.verse[2].words[0]) {
            treasure("SUPREME",W*.5f-std::min(W*.31f,H*.56f),H*.17f,H*.12f,slam(e),W*.4f);
            treasure("GALACTIC",W*.5f+std::min(W*.31f,H*.56f),H*.17f,H*.12f,slam(t-float(s.galactic)),W*.4f);
            treasure("CHICKEN EMPEROR",W/2,H*.885f,H*.15f,slam(t-float(s.emperor))*(1+.03f*beat),W*.94f);
        } else burning("CROWNED IN FLAME",H*.87f,H*.15f,slam(landed-.35f+.1f)*(1+.03f*beat),W*.92f);
        flash(e,1,.35f);
        flash(landed,.7f,.3f);
    } else if (act==Act::King || act==Act::Queen || act==Act::Champion) {
        const int n=act==Act::King ? 0 : act==Act::Queen ? 1 : 2;
        const float since=t-float(n==0 ? s.king : n==1 ? s.queen : s.champion);
        constexpr std::array<float,3> tints[]={{1.15f,.95f,.7f},{1.15f,.75f,1.05f},{.7f,1,1.25f}};
        constexpr const char* titles[][2]={{"KING","OF KINGS"},{"QUEEN","OF QUEENS"},{"CHAMPION","OF CHAMPIONS"}};
        constexpr Paint lights[]={{1,.75f,.25f,1},{1,.4f,.75f,1},{.4f,.8f,1,1}};
        Space::Cosmos sky;
        sky.time=t; sky.beat=beat;
        sky.deep=1.1f;
        sky.flight=.35f*(t-float(s.king))+.25f*(1-std::exp(-since*4));
        sky.tint=tints[n];
        sky.streaks=.8f*std::exp(-since*3);
        sky.streaked=t*1.5f;
        paint([&](Space& space) { space.draw(sky,aspect); });
        rays(W/2,H*.52f,n%2 ? -.35f : .35f,fade(lights[n],.10f+.14f*beat));
        // Rulers of smaller worlds bow on both sides.
        for (int side:{-1,1}) for (int i=3; i>=0; --i) {
            float size=H*(.25f-.028f*i), x=W/2+side*(H*(.43f+.17f*i)), ground=H*(.80f-.035f*i);
            float bow=smooth((since-.10f-.06f*i)/.25f)*(.75f+.25f*std::cos(time*6+i));
            if (x<-size || x>W+size) continue;
            float a=-side*.6f*bow;
            int who=n==1 ? int(Slot::Hen) : n==2 ? int(Crazy) : int(Normal);
            p.cut(who,x,ground-size*(.42f-.1f*bow),size*float(-side),size,a,skins[size_t(i+n)%4]);
            p.art(n==2 ? int(Star) : int(Crown),x-side*size*(.05f+.30f*bow),ground-size*(.90f-.22f*bow),size*.36f,a);
        }
        sovereign(W/2,H*.545f,H*(.62f+.05f*n)*(.75f+.25f*slam(since+.1f))*(1+.04f*beat),1,1,(n%2 ? -.06f : .06f)*std::cos(time*3));
        treasure(titles[n][0],W/2-std::min(W*.32f,H*.60f),H*.17f,H*.15f,slam(since)*(1+.03f*beat),W*.36f);
        treasure(titles[n][1],W/2+std::min(W*.32f,H*.60f),H*.17f,H*.15f,slam(since-.18f)*(1+.03f*beat),W*.36f);
        flash(since,.8f,.25f);
    } else {
        // Everything there is lies in the golden egg, and it isn't the only one.
        const float e=t-float(s.eternal), last=t-float(s.finale), up=smooth(last/.9f);
        Space::Cosmos sky;
        sky.time=t; sky.beat=beat;
        sky.flight=.25f*t;
        sky.egg=.60f+4.2f*std::exp(-e*3.0f)+.16f*up;
        sky.eggY=.10f*(1-up)-.62f*up;
        sky.others=smooth((e-.35f)/.9f);
        sky.orbit=.16f*t;
        paint([&](Space& space) { space.draw(sky,aspect); });
        // First he is inside, then he sits on top of it.
        const float inside=H*.5f*sky.egg*.95f, leave=smooth((last+.05f)/.7f);
        const float big=H*.52f*(1+.035f*beat), size=inside+(big-inside)*leave;
        const float y=H*(.5f-.5f*sky.eggY)+(leave>0 ? (H*.475f-H*(.5f-.5f*sky.eggY))*leave : 0);
        sovereign(W/2,y-H*.16f*std::sin(pi*leave)*(leave<1),size,1,1,.04f*std::sin(time*2.6f));
        for (int i=0; i<26; ++i) {                          // Stars rise from the egg.
            float speed=.22f+.2f*scatter(i,101), a=e*speed+scatter(i,102), part=a-std::floor(a);
            p.art(i%4 ? int(Star) : int(GoldenEgg),W/2+(scatter(i,103)-.5f)*W*(.3f+.8f*part),H*(1.08f-1.2f*part),H*(.02f+.03f*scatter(i,104)),a*6,{1,1,1,smooth(e)*std::sin(pi*part)});
        }
        if (act==Act::Eternal) {
            burning("ETERNAL",H*.80f,H*.23f,slam(e)*(1+.03f*beat),W*.94f);
            treasure(s.eternally,W/2,H*.945f,H*.075f,slam(e-.7f),W*.92f);
            flash(e,.9f,.4f);
        } else {
            bool second=last>1.5f;
            treasure(second ? "LONG LIVE THE EMPEROR!" : "YOU ARE THE",W/2,H*.075f,H*(second ? .10f : .085f),slam(second ? last-1.5f : last),W*.92f);
            burning("SUPREME GALACTIC",H*.76f,H*.125f,slam(last-.15f)*(1+.03f*beat),W*.92f);
            treasure("CHICKEN EMPEROR",W/2,H*.90f,H*.15f,slam(last-.35f)*(1+.03f*beat),W*.94f);
            flash(last,.7f,.3f);
            p.use(pictures);
            for (int k=std::max(0,int((last-2.1f)/.3f)); k<=int(last/.3f); ++k)
                rocket(W*(k%2 ? .04f+.26f*scatter(k,91) : .96f-.26f*scatter(k,91)),H*(.12f+.38f*scatter(k,92)),last-k*.3f,k);
        }
    }
    // Every cheer from a phone is a rocket.
    p.use(pictures);
    for (int i=0; i<Slot::cheers; ++i) if (float age=float(v.cheered[size_t(i)]); age>=0)
        rocket(W*(.08f+.84f*scatter(i*13+int((at-age)*20),93)),H*(.1f+.35f*scatter(i+int((at-age)*20),94)),age,i*7+int((at-age)*20));
    if (float left=float(v.song)+.4f-t; left<.8f) p.box(W/2,H/2,W+4,H+4,0,{.02f,.01f,.04f,smooth(1-left/.8f)});
}

// What the golden egg is worth, among all the universes
void Renderer::SlotScene::fortune() {
    Space::Cosmos sky;
    sky.time=time;
    sky.flight=at*.05f;
    sky.egg=.78f+.02f*std::sin(at*2);
    sky.others=1;
    sky.orbit=3+.12f*at;
    paint([&](Space& space) { space.draw(sky,W/H); });
    p.box(W/2,H/2,W+4,H+4,0,{.03f,.01f,.05f,.35f+.65f*smooth(1-at*2)});
    confetti(at,120,true);
    if (v.potWon) p.bold("WITH THE WHOLE POT!",W/2,H*.74f,H*.07f,0,cream,W*.9f,slam(at-.7f));
    treasure(Slot::credits(v.prize),W/2,H*.5f,H*.27f,slam(at-.1f),W*.92f);
}

void Renderer::drawSlot(const SlotMachine::View& v,int width,int height,int limit,const std::string& label,bool overFire) {
    constexpr int unit=SlotPainter::unit;
    if (!slotProgram) {
        slotProgram=gl::program(slotVertex,slotFragment);
        glUseProgram(slotProgram);
        glUniform1i(glGetUniformLocation(slotProgram,"picture"),unit);
        glUniform1i(glGetUniformLocation(slotProgram,"glyphs"),unit+1);
        glGenVertexArrays(1,&slotArray);
        glGenBuffers(1,&slotBuffer);
        glBindVertexArray(slotArray);
        glBindBuffer(GL_ARRAY_BUFFER,slotBuffer);
        int offset=0;
        for (auto [name,size]:{std::pair{"position",2},{"place",2},{"shape",4},{"tint",4}}) {
            auto at=GLuint(glGetAttribLocation(slotProgram,name));
            glEnableVertexAttribArray(at);
            glVertexAttribPointer(at,size,GL_FLOAT,GL_FALSE,12*sizeof(float),
                                  reinterpret_cast<void*>(offset*sizeof(float)));
            offset+=size;
        }
        glGenTextures(1,&slotTexture);
        glActiveTexture(GL_TEXTURE0+unit);
        gl::picture(slotTexture,assets+"slot.png",2048,3072);
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    }
    // The egg might be golden. Get the sky ready while everybody pushes.
    bool sky=v.party==Party::Egg && v.phase!=Phase::Idle;
    if (!sky) space.reset();
    else if (v.phase!=Phase::Spin && v.phase!=Phase::Show) {
        if (!space) space=std::make_unique<Space>(assets+"space/",limit>0);
        space->prepare();
        // Count only pictures of the sky, once everything is there.
        auto now=std::chrono::steady_clock::now();
        if (v.phase==Phase::Emperor && v.music>.3) space->pace(std::chrono::duration<double>(now-skyDrawn).count());
        skyDrawn=now;
    }
    // This is much cheaper than the fire, so allow full HD for crisp text. Over
    // the fire, which already fills the window, draw at the window's own size.
    // The sky is not cheap.
    bool heavy=v.phase==Phase::Emperor || (v.phase==Phase::Prize && v.party==Party::Egg && v.laid==Laid::Golden);
    int w=limit>0 && !overFire ? std::min(heavy ? limit : std::max(limit,1920),width) : width;
    int h=std::max(1,int(std::lround(double(w)*height/width)));
    if (w<width) {
        glActiveTexture(GL_TEXTURE0+unit);
        resizeTarget(w,h);
    } else glBindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(0,0,w,h);
    glBindVertexArray(slotArray);
    glBindBuffer(GL_ARRAY_BUFFER,slotBuffer);
    glUseProgram(slotProgram);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    // Shapes before the first text need a complete texture there too.
    glActiveTexture(GL_TEXTURE0+unit+1);
    glBindTexture(GL_TEXTURE_2D,textures[2]);
    // The party games need a wide picture. An upright screen shows them in its middle,
    // and the pan stays down at the fire.
    bool board=(v.phase<=Phase::Show && v.machine==Slot::Machine::Slot) || (v.phase==Phase::Ready && v.at<Slot::titleFrom), upright=!board && w*3<h*4;
    int tall=upright ? w*3/4 : h, below=!upright || overFire ? 0 : (h-tall)/2;
    if (upright && !overFire) {
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport(0,below,w,tall);
    SlotPainter p{*this,w,tall,{},slotTexture,below};
    SlotScene scene{p,v,float(w),float(tall),float(std::fmod(v.time,3600)),float(std::min(v.at,1e4)),textures[0],slotTexture};
    switch (v.phase) {
    case Phase::Idle: case Phase::Spin: case Phase::Fox: case Phase::Show:
        if (v.machine==Slot::Machine::Roulette) scene.table();
        else scene.board();
        break;
    case Phase::Intro: scene.intro(); break;
    case Phase::Fry: scene.fry(overFire); break;
    case Phase::Aim: case Phase::Flight: scene.toss(); break;
    case Phase::Push: case Phase::Hatch: scene.nest(); break;
    case Phase::Wheel: scene.wheel(); break;
    case Phase::Overrun: scene.overrun(); break;
    case Phase::Winner: scene.winner(); break;
    case Phase::Emperor: scene.emperor(); break;
    case Phase::Catch: scene.rain(); break;
    case Phase::Ready: case Phase::Whack: case Phase::Race: case Phase::Buckets: case Phase::Road:
    case Phase::Tower: case Phase::Choir: case Phase::Slaughter: case Phase::Treat: scene.quick(); break;
    case Phase::Roll: scene.table(); break;
    case Phase::Prize:
        if (v.party==Party::Fry) scene.fry(overFire);
        else if (v.party==Party::Throw) scene.toss();
        else if (v.party==Party::Overrun) scene.worth();
        else if (v.party==Party::Basket) scene.rain();
        else if (v.laid==Laid::Golden) scene.fortune();
        else scene.nest();
    }
    p.flush();
    glDisable(GL_BLEND);
    // Forget texts that have not been shown for a while, such as old balances.
    for (auto i=texts.begin(); i!=texts.end();) {
        if (++i->second.unused<90) ++i;
        else {
            glDeleteTextures(1,&i->second.texture);
            i=texts.erase(i);
        }
    }
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER,buffer);
    drawLabel(pairing,label,Effect::Plain,0.77f,0,1,w,h);
    if (w<width) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
        glBlitFramebuffer(0,0,w,h,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
    }
    if (auto err = glGetError()) throw std::runtime_error("GL error " + std::to_string(err));
}
