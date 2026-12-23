#include "space.hpp"
#include "gl.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_LINEAR
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "vendor/stb_image.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

namespace {
constexpr int firstUnit=9;                          // Up to 15. The slot machine binds its own two again
constexpr float focal=2.4142f;                      // 45 degrees from top to bottom

constexpr auto vertexShader=R"(
in vec2 position;
out vec2 p;
uniform vec4 place;
uniform float aspect;
void main() {
    gl_Position = vec4(place.xy+position*place.zw,0.0,1.0);
    p = position*vec2(aspect,1.0);
}
)";
// The two skies share this.
constexpr auto starShader=R"(
float hash(vec3 v) { v = fract(v*0.3183099+vec3(0.71,0.113,0.419)); v *= 17.0; return fract(v.x*v.y*v.z*(v.x+v.y+v.z)); }
// One star in some of the cells around us.
vec3 stars(vec3 d) {
    vec3 sum = vec3(0.0);
    for (int i=0; i<2; ++i) {
        float cells = i==0 ? 38.0 : 85.0;
        vec3 g = d*cells, cell = floor(g);
        float chance = hash(cell);
        if (chance<0.90) continue;
        vec3 at = cell+0.25+0.5*vec3(hash(cell+7.0),hash(cell+13.0),hash(cell+29.0));
        float far = length(g-at), bright = (chance-0.90)*10.0;
        sum += mix(vec3(1.0,0.78,0.6),vec3(0.7,0.83,1.0),hash(cell+3.0))*bright*bright*exp(-far*far*(i==0 ? 700.0 : 160.0));
    }
    return sum;
}
// They rush towards the middle while we leave them behind.
vec3 rush(vec2 p,float amount,float flown) {
    if (amount<=0.0) return vec3(0.0);
    vec3 sum = vec3(0.0);
    float angle = atan(p.y,p.x), r = length(p)+0.001;
    for (int i=0; i<3; ++i) {
        float lanes = 70.0+50.0*float(i), lane = floor((angle/6.2832+0.5)*lanes);
        float a = hash(vec3(lane,float(i),3.0)), b = hash(vec3(lane,float(i),11.0));
        float across = abs(fract((angle/6.2832+0.5)*lanes)-0.5)*r*3.0;
        float along = fract(log(r)*0.45+flown*(0.6+0.8*a)+b*7.0);
        sum += mix(vec3(0.6,0.75,1.0),vec3(1.0,0.9,0.75),a)*smoothstep(0.035,0.0,across*across*9.0)*pow(along,14.0)*min(r*1.6,1.0);
    }
    return sum*amount;
}
)";
constexpr auto skyShader=R"(
in vec2 p;
out vec4 color;
uniform sampler2D alps, wide, europe, earth, maps, moonMap, band;
uniform mat3 view, globe;
uniform vec3 eye, sunDir, sunSeen;
uniform vec4 moon;
uniform float outside, height, clouds, starlight, glare, streaks, streaked, time, focalLength;

float edge(vec2 uv) { vec2 e = min(uv,1.0-uv); return smoothstep(0.0,0.16,min(e.x,e.y)); }
vec2 place(vec3 g) { return vec2(atan(g.y,g.x)/6.2831853+0.5,0.5-asin(clamp(g.z,-1.0,1.0))/3.1415927); }

void main() {
    vec3 seen = normalize(vec3(p,focalLength)), d = view*seen;
    vec3 center = eye+vec3(0.0,0.0,1.0);
    float along = dot(d,center), space = 1.0;
    vec3 s, sum;
    // How far this ray stays away from the middle of the Earth. Two ways, each precise at its distances.
    vec3 miss = center-d*along;
    float closest = length(miss), inside;
    if (height<40.0) {
        inside = along*along-outside;
        float far = outside/(-along+sqrt(max(inside,0.0)));
        s = eye+far*d;
        if (along>0.0) { inside = -1.0; closest = length(center); }
    } else {
        inside = along<0.0 ? 1.0-closest*closest : -1.0;
        s = miss-d*sqrt(max(inside,0.0))-vec3(0.0,0.0,1.0);
    }
    float hit = clamp(0.5+inside/max(fwidth(inside),1e-9),0.0,1.0);
    vec3 n = inside>0.0 ? normalize(s+vec3(0.0,0.0,1.0)) : normalize(miss);
    if (inside<=0.0) s = n-vec3(0.0,0.0,1.0);

    vec2 uv = place(globe*n);
    vec3 far = texture(earth,uv).rgb, map = texture(maps,uv+vec2(time*0.0006,0.0)).rgb, still = texture(maps,uv).rgb;
    vec2 a = vec2(s.x,-s.y)/0.025+0.5, b = vec2(s.x,-s.y)/0.11+0.5, c = vec2(s.x,-s.y)/0.66+0.5;
    vec3 near = texture(alps,a).rgb, middle = texture(wide,b).rgb, large = texture(europe,c).rgb;
    float front = step(0.0,n.z);
    vec3 ground = mix(far,large,edge(c)*front);
    ground = mix(ground,middle,edge(b)*front);
    ground = mix(ground,near,edge(a)*front);
    ground *= ground;

    float sun = dot(n,sunDir), mu = max(dot(n,-d),0.0);
    float day = smoothstep(-0.10,0.28,sun), light = pow(max(sun,0.0),0.75)*1.5;
    float white = map.r*clouds;
    white = smoothstep(0.02,0.95,white);
    float shade = texture(maps,uv+vec2(time*0.0006-0.0018,-0.0012)).r*clouds;
    ground *= 1.0-0.45*smoothstep(0.1,0.9,shade)*(1.0-white);
    vec3 lit = ground*light;
    // The sun on the sea
    vec3 halfway = normalize(sunDir-d);
    lit += vec3(1.0,0.86,0.62)*pow(max(dot(n,halfway),0.0),70.0)*still.b*0.55*day*(1.0-white);
    lit = mix(lit,vec3(0.96,0.98,1.0)*light*0.92,white*0.93);
    // Cities at night
    lit += vec3(1.0,0.66,0.3)*still.g*still.g*2.6*(1.0-day)*(1.0-0.8*white);
    // Air: thicker towards the edge, and red where the sun goes down
    vec3 air = mix(vec3(0.75,0.32,0.12),vec3(0.24,0.5,1.0),smoothstep(-0.02,0.3,sun));
    float thick = 1.0-exp(-(0.055+0.05*smoothstep(0.02,0.5,height))/(mu+0.055));
    lit = mix(lit,air*(0.25+0.75*light),thick*day);

    // Beyond the edge the air glows for a moment.
    float scale = mix(0.0035,0.013,smoothstep(0.01,0.6,height)), up = max(closest-1.0,0.0);
    float rim = exp(-up/scale)*smoothstep(-0.16,0.25,sun);
    vec3 sky = vec3(0.0);
    float dark = starlight*(1.0-rim);
    if (hit<1.0) {
        vec3 w = vec3(d.x*0.62+d.z*0.78,d.y,d.z*0.62-d.x*0.78);
        w = vec3(w.x,w.y*0.80-w.z*0.60,w.y*0.60+w.z*0.80);
        vec3 glow = texture(band,place(w)).rgb;
        sky = (glow*glow*0.27+stars(w)*1.3)*dark;
    }
    sky += air*rim*1.25+vec3(0.55,0.75,1.0)*pow(rim,4.0)*0.5;
    sum = mix(sky,lit,hit);

    // The Moon passes by.
    if (moon.w>0.0) {
        float k = dot(moon.xyz,seen);
        vec3 q = seen*k-moon.xyz;
        float r = length(q)/moon.w, soft = fwidth(r);
        if (k>0.0 && r<1.0+soft) {
            vec3 m = (q-seen*sqrt(max(0.0,1.0-r*r))*moon.w)/moon.w;
            vec3 local = vec3(m.x*0.5+m.z*0.866,-m.x*0.866+m.z*0.5,m.y);
            vec2 mv = place(local.xyz);
            float lum = texture(moonMap,mv).r, east = texture(moonMap,mv+vec2(0.0012,0.0)).r, north = texture(moonMap,mv+vec2(0.0,0.0024)).r;
            float sunny = dot(m,sunSeen)+(lum-east+lum-north)*0.35;
            vec3 rock = vec3(1.0,0.97,0.93)*lum*lum*1.75*smoothstep(-0.03,0.9,sunny)*1.25+vec3(0.10,0.14,0.22)*lum*0.12;
            sum = mix(sum,rock,smoothstep(1.0+soft,1.0-soft,r));
        }
    }
    sum += rush(p,streaks,streaked);
    // The Sun, with its rays
    if (glare>0.0) {
        float away = acos(clamp(dot(seen,sunSeen),-1.0,1.0));
        vec2 at = seen.xy-sunSeen.xy;
        float spin = atan(at.y,at.x), rays = 0.75+0.25*sin(spin*7.0+1.3)*sin(spin*11.0-time*0.4);
        sum += vec3(1.0,0.87,0.66)*glare*(0.0016/(away*away+0.00035)+0.045*rays/(away+0.05));
        sum += vec3(0.6,0.75,1.0)*glare*0.16*exp(-abs(at.y)*130.0)*exp(-abs(at.x)*3.0);
    }
    sum = 1.0-exp(-sum*1.55);
    color = vec4(sqrt(sum),1.0);
}
)";
constexpr auto cosmosShader=R"(
in vec2 p;
out vec4 color;
uniform sampler2D galaxy, deep, band;
uniform vec4 disc;                                  // Size, tilt, turn and light
uniform vec4 lies;                                  // On the screen and in its picture
uniform vec3 tint;
uniform vec4 egg;                                   // Place, size, and how much of the others we see
uniform float farther, flight, streaks, streaked, time, beat, orbit, aspect, focalLength;

// Galaxies in three layers. Each one shrinks into the distance and starts again.
vec3 galaxies(vec2 q,float fly) {
    vec3 sum = vec3(0.0);
    for (int i=0; i<3; ++i) {
        float part = fract(fly+float(i)/3.0), size = exp2(-2.4*part+1.2), turn = 1.9*float(i);
        vec2 r = mat2(cos(turn),sin(turn),-sin(turn),cos(turn))*q;
        vec3 c = texture(deep,r*0.36/size+vec2(0.37,0.61)*float(i)+0.5).rgb;
        c = max(c-0.075,0.0)*1.12;
        sum += c*c*2.6*sin(3.14159*part);
    }
    return sum;
}
// Zero in the middle and one on the shell
float shell(vec2 q) { return length(vec2(q.x*(1.0+0.2*q.y)*1.24,q.y)); }
// A universe behind glass, in a golden shell
vec4 universe(vec2 q,float r,vec3 hue,float seed,float soft) {
    vec2 bent = q*(0.75+0.55*r*r);
    vec3 c = galaxies(bent*0.9+seed*3.1,flight*0.6+seed)*hue*1.5;
    c += hue*vec3(0.05,0.03,0.12)*(1.2-r)+hue*vec3(0.20,0.13,0.34)*exp(-dot(q-vec2(0.1,-0.1),q-vec2(0.1,-0.1))*5.0);
    float rim = smoothstep(0.62,1.0,r);
    c = mix(c,vec3(1.0,0.50,0.055)*(0.42+0.95*smoothstep(-0.9,0.9,q.y-q.x*0.6)+0.25*beat),pow(rim,1.6)*0.96);
    vec2 shine = q-vec2(-0.30,0.44);
    c += vec3(1.0,0.96,0.85)*(0.85*exp(-dot(shine*vec2(1.5,1.0),shine*vec2(1.5,1.0))*42.0)+0.10*smoothstep(0.5,0.0,length(shine)));
    return vec4(c,smoothstep(1.0+soft,1.0-soft,r));
}
void main() {
    vec3 seen = normalize(vec3(p,focalLength));
    vec3 sum = vec3(0.0);
    float open = egg.z>0.0 ? 0.0 : 1.0;
    if (open>0.5) {
        if (farther>0.0) sum += galaxies(p,flight)*tint*farther;
        if (disc.w>0.0) {
            // Its disc is a plane that we see from the side.
            vec3 normal = vec3(0.0,sin(disc.y),-cos(disc.y)), across = vec3(0.0,cos(disc.y),sin(disc.y));
            vec3 ray = vec3((p-lies.xy)/focalLength,1.0);
            float far = -cos(disc.y)/min(dot(ray,normal),-0.02);
            vec3 at = ray*far-vec3(0.0,0.0,1.0);
            vec2 q = vec2(at.x,dot(at,across))*focalLength/disc.x;
            q = mat2(cos(disc.z),sin(disc.z),-sin(disc.z),cos(disc.z))*q;
            vec2 uv = vec2(q.x,-q.y)*0.5+lies.zw;
            vec3 c = texture(galaxy,uv).rgb;
            float r = length(uv-0.5)*2.0, fade = smoothstep(1.0,0.78,r);
            c = max(c-0.03,0.0);
            c = c*c*(1.0+1.6*c)*1.7+vec3(1.0,0.72,0.42)*(0.65+0.25*beat)*exp(-r*r*26.0);
            sum += c*fade*disc.w*(1.0+0.25*beat);
            sum += stars(normalize(vec3(p.x+time*0.01,p.y,focalLength)))*0.7*disc.w*(1.0-0.8*fade*min(1.0,c.b*3.0));
        }
        sum += rush(p,streaks,streaked);
    } else {
        // Outside of everything
        float y = p.y*0.5+0.5;
        sum = mix(vec3(0.045,0.006,0.075),vec3(0.010,0.008,0.05),y);
        float angle = atan(p.y-egg.y,p.x-egg.x), away = length(p-egg.xy);
        sum += vec3(1.0,0.55,0.12)*(0.10+0.10*beat)*(0.5+0.5*sin(angle*14.0+time*0.7))*exp(-away*0.9)*egg.w;
        sum += stars(normalize(vec3(p+time*0.006,focalLength)))*0.5;
        // More universes, from the back to the front
        for (int i=0; i<9; ++i) {
            float k = float(i), turn = orbit+k*2.39996, depth = 0.35+0.065*k;
            vec2 at = egg.xy*0.4+vec2(cos(turn)*aspect*(0.42+0.07*k),0.10+sin(turn)*(0.36+0.045*k)*1.1);
            float size = 0.42*depth*egg.w+0.0001;
            vec2 q = (p-at)/size;
            q = mat2(cos(0.25*sin(time+k)),sin(0.25*sin(time+k)),-sin(0.25*sin(time+k)),cos(0.25*sin(time+k)))*q;
            float r = shell(q);
            sum += vec3(1.0,0.6,0.2)*0.05*depth*exp(-max(r-1.0,0.0)*5.0)*egg.w;
            if (r<1.1) {
                vec3 hue = 0.62+0.5*cos(6.2832*(k*0.31+vec3(0.0,0.33,0.67)));
                vec4 c = universe(q,r,hue,k*0.37,0.006/size);
                sum = mix(sum,c.rgb*(0.35+0.75*depth),c.a*min(1.0,egg.w*2.0));
            }
        }
        vec2 q = (p-egg.xy)/egg.z;
        float r = shell(q);
        sum += vec3(1.0,0.62,0.18)*(0.35+0.4*beat)*exp(-max(r-1.0,0.0)*4.5);
        if (r<1.1) {
            vec4 c = universe(q,r,vec3(1.0),0.0,0.004/egg.z);
            sum = mix(sum,c.rgb,c.a);
        }
    }
    sum = 1.0-exp(-sum*1.5);
    color = vec4(sqrt(sum),1.0);
}
)";
constexpr auto copyShader=R"(
in vec2 p;
out vec4 color;
uniform sampler2D canvas;
void main() { color = texture(canvas,p*0.5+0.5); }
)";
constexpr auto fireShader=R"(
in vec2 p;
out vec4 color;
uniform sampler2D noise;
uniform float time, seed, strength;
void main() {
    float y = p.y*0.5+0.5;
    vec2 q = vec2(p.x*0.55+seed,y*0.42-time*0.62);
    float a = texture(noise,q).r-0.5, b = texture(noise,q*2.1+vec2(0.3,-time*0.5)).g-0.5, c = texture(noise,q*4.3+vec2(0.7,-time*0.9)).b-0.5;
    float x = p.x+(a*1.5+b*0.8)*y*1.1;
    float body = 1.0-pow(abs(x)/(0.80*sqrt(max(1.0-y*0.72,0.05))),2.2);
    float heat = (body-y*1.05+(a*1.7+b*1.5+c*0.9)*(0.35+y))*strength;
    heat *= smoothstep(0.0,0.10,y)*smoothstep(1.0,0.8,abs(p.x))*smoothstep(1.0,0.75,y);
    heat = clamp(heat*1.7,0.0,1.6);
    vec3 fire = vec3(1.25,0.0,0.0)*smoothstep(0.0,0.45,heat)+vec3(0.0,0.68,0.0)*smoothstep(0.12,0.95,heat)+vec3(0.0,0.10,0.55)*smoothstep(0.75,1.6,heat);
    color = vec4(min(fire,1.0),smoothstep(0.0,0.7,heat)*0.85);
}
)";

struct Vector { double x, y, z; };
Vector operator*(Vector a,double s) { return {a.x*s,a.y*s,a.z*s}; }
Vector operator+(Vector a,Vector b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
double dot(Vector a,Vector b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Vector cross(Vector a,Vector b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
Vector unit(Vector a) { return a*(1/std::sqrt(dot(a,a))); }
constexpr double latitude=46.45*3.14159265358979/180, longitude=8.05*3.14159265358979/180;
} // namespace

Space::Space(const std::string& folder,bool small) : small(small) {
    glGenTextures(Count,textures.data());
    reader=std::thread([this,folder,small] {
        constexpr const char* names[]={"alps","alps-wide","europe","earth","earth-maps","moon","milkyway","galaxy","galaxies"};
        for (int i=0; i<Count; ++i) {
            auto& image=images[size_t(i)];
            int channels=0;
            auto path=folder+names[i]+".jpg";
            if (auto* data=stbi_load(path.c_str(),&image.width,&image.height,&channels,3)) {
                int step=small && (i==Maps || i==Moon || i==Band || i==Galaxy) ? 2 : 1, w=image.width/step, h=image.height/step;
                image.pixels.resize(size_t(w)*size_t(h)*4);
                for (int y=0; y<h; ++y) for (int x=0; x<w; ++x) {
                    auto* to=&image.pixels[(size_t(y)*size_t(w)+size_t(x))*4];
                    for (int c=0; c<3; ++c) {
                        int sum=0;
                        for (int k=0; k<step*step; ++k) sum+=data[(size_t(y*step+k/step)*size_t(image.width)+size_t(x*step+k%step))*3+size_t(c)];
                        to[c]=static_cast<unsigned char>(sum/(step*step));
                    }
                    to[3]=255;
                }
                stbi_image_free(data);
                image.width=w;
                image.height=h;
            } else {
                // A black sky is better than none.
                failure="Cannot read "+path;
                image.width=image.height=1;
                image.pixels={0,0,0,255};
            }
            read=i+1;
        }
    });
}

Space::~Space() {
    reader.join();
    glDeleteTextures(Count,textures.data());
    for (unsigned program:{sky,cosmos,fire,copy}) if (program) glDeleteProgram(program);
    if (array) glDeleteVertexArrays(1,&array);
    if (buffer) glDeleteBuffers(1,&buffer);
    if (canvas) glDeleteFramebuffers(1,&canvas);
    if (canvasTexture) glDeleteTextures(1,&canvasTexture);
}

bool Space::prepare() {
    if (uploaded==Count) return true;
    if (!sky) {
        sky=gl::program(vertexShader,(std::string(starShader)+skyShader).c_str());
        cosmos=gl::program(vertexShader,(std::string(starShader)+cosmosShader).c_str());
        fire=gl::program(vertexShader,fireShader);
        copy=gl::program(vertexShader,copyShader);
        glGenVertexArrays(1,&array);
        glGenBuffers(1,&buffer);
        glBindVertexArray(array);
        glBindBuffer(GL_ARRAY_BUFFER,buffer);
        constexpr float corners[]={-1,-1, 1,-1, -1,1, 1,1};
        glBufferData(GL_ARRAY_BUFFER,sizeof(corners),corners,GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,nullptr);
        return false;
    }
    if (uploaded==read) return false;
    auto& image=images[size_t(uploaded)];
    bool around=uploaded==Earth || uploaded==Maps || uploaded==Moon || uploaded==Band, tile=uploaded==Deep;
    glActiveTexture(GL_TEXTURE0+firstUnit);
    glBindTexture(GL_TEXTURE_2D,textures[size_t(uploaded)]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,image.width,image.height,0,GL_RGBA,GL_UNSIGNED_BYTE,image.pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,around ? GL_REPEAT : tile ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,tile ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE);
    image={};
    return ++uploaded==Count;
}

void Space::finish() {
    while (!prepare()) std::this_thread::yield();
}

void Space::bind(unsigned program,const char* name,int unit,Picture picture) {
    glActiveTexture(GL_TEXTURE0+GLenum(firstUnit+unit));
    glBindTexture(GL_TEXTURE_2D,textures[picture]);
    glUniform1i(glGetUniformLocation(program,name),firstUnit+unit);
}

void Space::pace(double seconds) {
    if (!small || seconds<=0 || seconds>.5) return;
    slow+=seconds;
    if (++counted<8) return;
    if (slow/counted>.042 && share>2) --share;
    slow=0;
    counted=0;
}

// Runs the program that is ready, for the whole picture.
void Space::fill() {
    GLint window[4], target=0, program=0;
    glGetIntegerv(GL_VIEWPORT,window);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING,&target);
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glUniform4f(glGetUniformLocation(GLuint(program),"place"),0,0,1,1);
    if (share==4) {
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        return;
    }
    int w=std::max(1,window[2]*share/4), h=std::max(1,window[3]*share/4);
    if (!canvas) {
        glGenFramebuffers(1,&canvas);
        glGenTextures(1,&canvasTexture);
    }
    if (w!=canvasWidth || h!=canvasHeight) {
        GLint before=0;
        glActiveTexture(GL_TEXTURE0+firstUnit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&before);
        glBindTexture(GL_TEXTURE_2D,canvasTexture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        for (auto side:{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D,side,GL_LINEAR);
        for (auto side:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D,side,GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER,canvas);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,canvasTexture,0);
        glBindTexture(GL_TEXTURE_2D,GLuint(before));
        canvasWidth=w;
        canvasHeight=h;
    }
    glBindFramebuffer(GL_FRAMEBUFFER,canvas);
    glViewport(0,0,w,h);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glBindFramebuffer(GL_FRAMEBUFFER,GLuint(target));
    glViewport(window[0],window[1],window[2],window[3]);
    glUseProgram(copy);
    glActiveTexture(GL_TEXTURE0+firstUnit);
    glBindTexture(GL_TEXTURE_2D,canvasTexture);
    glUniform1i(glGetUniformLocation(copy,"canvas"),firstUnit);
    glUniform1f(glGetUniformLocation(copy,"aspect"),1);
    glUniform4f(glGetUniformLocation(copy,"place"),0,0,1,1);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
}

void Space::draw(const Sky& s,float aspect) {
    finish();
    glUseProgram(sky);
    glBindVertexArray(array);
    auto at=[&](const char* name) { return glGetUniformLocation(sky,name); };
    constexpr const char* names[]={"alps","wide","europe","earth","maps","moonMap","band"};
    for (int i=0; i<int(std::size(names)); ++i) bind(sky,names[i],i,Picture(i));

    // The camera, in the glacier's own coordinates. Doubles keep the last meters.
    const auto& c=s.camera;
    double back=std::atan(c.height*std::tan(c.tilt));   // It looks at the glacier from the side.
    Vector ahead{std::sin(c.heading),std::cos(c.heading),0};
    Vector zenith=unit(Vector{std::sin(c.east),-std::sin(c.south),std::cos(c.south)*std::cos(c.east)}+ahead*-std::tan(back));
    Vector north=unit(Vector{0,1,0}+zenith*-zenith.y), east=cross(north,zenith);
    Vector head=north*std::cos(c.heading)+east*std::sin(c.heading);
    Vector forward=zenith*-std::cos(c.tilt)+head*std::sin(c.tilt), up=zenith*std::sin(c.tilt)+head*std::cos(c.tilt), right=cross(forward,up);
    Vector eye=zenith*(1+c.height)+Vector{0,0,-1};
    float view[]={float(right.x),float(right.y),float(right.z),float(up.x),float(up.y),float(up.z),float(forward.x),float(forward.y),float(forward.z)};
    glUniformMatrix3fv(at("view"),1,GL_FALSE,view);
    glUniform3f(at("eye"),float(eye.x),float(eye.y),float(eye.z));
    glUniform1f(at("outside"),float(c.height*(2+c.height)));
    glUniform1f(at("height"),float(c.height));
    // From there to the Earth's own axes: X through Greenwich, Z through the pole
    double sf=std::sin(latitude), cf=std::cos(latitude), sl=std::sin(longitude), cl=std::cos(longitude);
    float globe[]={float(-sl),float(cl),0, float(-sf*cl),float(-sf*sl),float(cf), float(cf*cl),float(cf*sl),float(sf)};
    glUniformMatrix3fv(at("globe"),1,GL_FALSE,globe);
    // It is afternoon in Europe, and night in the east.
    Vector sun=unit({-.72,-.38,.62});
    glUniform3f(at("sunDir"),float(sun.x),float(sun.y),float(sun.z));
    glUniform3f(at("sunSeen"),s.sun[0],s.sun[1],s.sun[2]);
    glUniform4f(at("moon"),s.moon[0],s.moon[1],s.moon[2],s.moon[3]);
    glUniform1f(at("clouds"),s.clouds);
    glUniform1f(at("starlight"),s.stars);
    glUniform1f(at("glare"),s.glare);
    glUniform1f(at("streaks"),s.streaks);
    glUniform1f(at("streaked"),s.streaked);
    glUniform1f(at("time"),s.time);
    glUniform1f(at("focalLength"),focal);
    glUniform1f(at("aspect"),aspect);
    fill();
}

void Space::draw(const Cosmos& s,float aspect) {
    finish();
    glUseProgram(cosmos);
    glBindVertexArray(array);
    auto at=[&](const char* name) { return glGetUniformLocation(cosmos,name); };
    bind(cosmos,"galaxy",0,Galaxy);
    bind(cosmos,"deep",1,Deep);
    glUniform4f(at("disc"),s.size,s.tilt,s.spin,s.galaxy);
    glUniform4f(at("lies"),s.x,s.y,s.fromX,s.fromY);
    glUniform3f(at("tint"),s.tint[0],s.tint[1],s.tint[2]);
    glUniform4f(at("egg"),s.eggX,s.eggY,s.egg,s.others);
    glUniform1f(at("farther"),s.deep);
    glUniform1f(at("flight"),s.flight);
    glUniform1f(at("streaks"),s.streaks);
    glUniform1f(at("streaked"),s.streaked);
    glUniform1f(at("time"),s.time);
    glUniform1f(at("beat"),s.beat);
    glUniform1f(at("orbit"),s.orbit);
    glUniform1f(at("focalLength"),focal);
    glUniform1f(at("aspect"),aspect);
    fill();
}

void Space::flame(float x,float y,float halfW,float halfH,float time,float seed,float strength,unsigned noise) {
    finish();
    glUseProgram(fire);
    glBindVertexArray(array);
    auto at=[&](const char* name) { return glGetUniformLocation(fire,name); };
    glActiveTexture(GL_TEXTURE0+firstUnit);
    glBindTexture(GL_TEXTURE_2D,noise);
    glUniform1i(at("noise"),firstUnit);
    glUniform1f(at("time"),time);
    glUniform1f(at("seed"),seed);
    glUniform1f(at("strength"),strength);
    glUniform1f(at("aspect"),1);
    glUniform4f(at("place"),x,y,halfW,halfH);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
}
