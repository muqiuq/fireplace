#include "fire.hpp"
#include "hearth.hpp"

#include <cmath>

namespace {
float mix(float a, float b, float t) { return a + t * (b - a); }

float ramp(float start,float end,float t) {
    float x=std::clamp((t-start)/(end-start),0.f,1.f);
    return x*x*(3-2*x);
}

// Dust catches in the middle, then curls outwards in the rising air.
float flare(float t) {
    return ramp(0.06f,0.31f,t)*(1-ramp(0.35f,1.48f,t));
}

struct Vent {
    int layer;
    float x, radius, strength;
};

// Positions and radii in the photograph. Narrow jets form tips and broad
// sources form the luminous body around the base of a flame.
constexpr Vent vents[] = {
    {0,195,48,0.57f}, {0,302,68,0.74f}, {0,409,91,0.91f},
    {0,493,48,0.85f}, {0,573,94,0.66f}, {0,683,65,0.90f},
    {0,773,90,1.14f}, {0,870,59,0.86f}, {0,955,96,1.04f},
    {0,1046,47,0.85f}, {0,1144,73,0.70f}, {0,1251,58,0.91f},
    {0,1330,79,0.76f}, {0,1448,48,0.58f}, {0,1570,54,0.71f},
    {1,290,49,0.49f}, {1,381,50,0.70f}, {1,471,36,0.55f},
    {1,985,49,0.65f}, {1,1083,85,0.86f}, {1,1182,43,0.71f},
    {1,1284,62,0.71f}, {1,1396,71,0.98f}, {1,1501,40,0.64f},
    {1,1629,59,0.66f}, {1,1743,48,0.58f},
    {2,143,38,0.48f}, {2,309,41,0.41f}, {2,649,36,0.54f},
    {2,752,56,0.58f}, {2,921,35,0.44f}, {2,1148,48,0.5f},
    {2,1224,35,0.54f}, {2,1345,50,0.42f}, {2,1712,35,0.48f}
};

float sourceHeight(const Vent& vent, const hearth::Stack& stack) {
    return stack.sourceHeight(vent.layer,vent.x) * Fire::height / hearth::height;
}

std::uint8_t byte(float value) {
    return static_cast<std::uint8_t>(std::clamp(value * 255.0f + 0.5f, 0.0f, 255.0f));
}
} // namespace

Fire::Fire(unsigned seed) : rng(seed), air(count), next(count),
    pressure(count), divergence(count), curl(count), glow(count) {
    for (auto& cell : air) cell.v = 1.2f;
    particles.reserve(128);
    stack.update(0);
}

void Fire::setHeat(float value) {
    intensity = std::clamp(value, 0.5f, 1.4f);
}

float Fire::random() { return float(rng() >> 8) * (1.0f / 16777216.0f); }

Fire::Cell Fire::sample(float x, float y) const {
    x = std::clamp(x, 0.0f, width - 1.001f);
    y = std::clamp(y, 0.0f, height - 1.001f);
    int i = int(y) * width + int(x);
    float tx = x - int(x), ty = y - int(y);
    auto lerp = [](const Cell& a, const Cell& b, float t) {
        return Cell{mix(a.u,b.u,t), mix(a.v,b.v,t),
                    {mix(a.gas[0],b.gas[0],t), mix(a.gas[1],b.gas[1],t),
                     mix(a.gas[2],b.gas[2],t)}};
    };
    return lerp(lerp(air[i], air[i+1], tx),
                lerp(air[i+width], air[i+width+1], tx), ty);
}

void Fire::advect() {
    // Semi-Lagrangian backtrace. Gas cools fastest at the exposed coals.
    for (int y = 0; y < height; ++y) {
        const float loss = 0.018f + 0.0015f * std::max(0, y - height + 23);
        for (int x = 0; x < width; ++x) {
            int i = y*width + x;
            Cell c = sample(x - air[i].u, y - air[i].v);
            c.gas[0] = std::max(0.0f, c.gas[0] - loss);
            c.gas[1] = std::max(0.0f, c.gas[1] - loss * 1.18f);
            c.gas[2] = std::max(0.0f, c.gas[2] - loss * 2.1f);
            float hot = std::max({c.gas[0], c.gas[1], c.gas[2]});
            c.v = 0.89f * c.v + 0.133f + 0.209f * hot;
            c.u = 0.95f * c.u + 0.063f * gust + 0.00022f * (width/2 - x);
            next[i] = c;
        }
    }
    air.swap(next);
}

void Fire::inject() {
    // Each pocket of wood gas breathes on several different time scales.
    // Meandering the jets also sheds vortices into the surrounding flow.
    double t = seconds();
    gust = float(0.31*std::sin(t*1.32) + 0.24*std::sin(t*3.1) + 0.15*std::sin(t*0.41));
    float fuelLeft=burn.level();
    float supplyScale=std::sqrt(fuelLeft)*std::min(1.f,fuelLeft*6);
    // Cold wood obstructs the draft, then releases gas as it heats up.
    // Keep this transient separate from the user's intensity setting.
    float age=float(burn.sinceLog);
    float smother=ramp(0,0.8f,age)*(1-ramp(1.2f,4.2f,age));
    float catchFire=ramp(1.6f,5.3f,age)*(1-ramp(5.3f,15.f,age));
    supplyScale*=1-0.52f*smother+0.33f*catchFire;
    for (auto vent : vents) {
        double phase = vent.x * 0.135 + vent.layer;
        float pulse = float(0.78 + 0.23*std::sin(phase + t*(2.0 + 0.001*vent.x))
            + 0.16*std::sin(3*phase - t*7.9) + 0.14*std::sin(7*phase + t*18.1));
        // Slower changes in the fuel supply move the strongest burn from
        // one end of a log to the other over the course of a long session.
        float supply = float(1.0 + 0.14*std::sin(vent.x*0.005 + t*0.73)
                                  + 0.09*std::sin(phase*9 - t*0.29));
        // Concentrate the remaining heat around the actual pieces. A single
        // log should not feed jets out at both edges of an empty hearth.
        float local=0;
        for (const auto& log:stack.logs) {
            if (log.age>=1) continue;
            float d=std::abs(vent.x-log.x)/log.length;
            local=std::max(local,(1-ramp(0.39f,0.66f,d))*(1-ramp(0.87f,1.f,log.age)));
        }
        float focus=mix(0.18f+1.18f*local,1.f,ramp(0.25f,0.80f,fuelLeft));
        float fuel = std::min(1.0f, vent.strength * pulse * supply * intensity)*supplyScale*focus;
        float dust=0;
        if (burn.sinceDust<2.0) {
            float distance=std::abs(vent.x-970.f)/760.f;
            float delay=0.38f*distance+0.07f*std::sin(float(phase)*3);
            dust=flare(float(burn.sinceDust)-delay)*(1-ramp(0.35f,1.f,distance));
            // Feed individual jets, letting advection carry the hot gas up.
            fuel+=dust*(0.38f+0.60f*pulse)*(vent.layer==2 ? 0.47f : 1.f);
        }
        float sway = float(0.66*std::sin(phase*5 + t*9.3) + 0.47*std::sin(phase + t*16));
        float r = vent.radius * width / hearth::width;
        float cx = vent.x * width / hearth::width + sway * r*0.45f;
        float cy = sourceHeight(vent,stack) - (vent.layer == 2 ? 2 : 5);
        float radius = r * (0.72f + 0.16f * sway);
        int left = std::max(0, int(cx - radius));
        int right = std::min(width-1, int(cx + radius));
        for (int x = left; x <= right; ++x) {
            float dx = (x - cx) / radius;
            float shape = std::max(0.0f, 1.0f - dx * dx);
            for (int y = std::max(0,int(cy)-4); y <= std::min(height-1,int(cy)+3); ++y) {
                Cell& c = air[y*width + x];
                float mask = shape * (1 - 0.067f*(y-cy)*(y-cy));
                float power = std::max(0.0f, mask)*fuel;
                c.gas[vent.layer] = std::max(c.gas[vent.layer], power);
                c.v += power * (0.23f+0.22f*dust);
                c.u += (sway - dx * 0.5f) * power * 0.40f;
            }
        }
    }
}

void Fire::project() {
    // Estimate curl and divergence, then relax the pressure Poisson equation.
    // Reuse last step's pressure as the initial guess.
    for (int y=1; y<height-1; ++y) {
        for (int i=y*width+1; i<(y+1)*width-1; ++i) {
            divergence[i] = -0.5f * (air[i+1].u - air[i-1].u + air[i+width].v - air[i-width].v);
            curl[i] = 0.5f * (air[i+1].v - air[i-1].v - air[i+width].u + air[i-width].u);
        }
    }
    for (int pass=0; pass<4; ++pass) {
        for (int y=1; y<height-1; ++y) {
            for (int i=y*width+1; i<(y+1)*width-1; ++i) {
                pressure[i] = 0.25f * (divergence[i] + pressure[i-1] + pressure[i+1]
                                       + pressure[i-width] + pressure[i+width]);
            }
        }
    }
    for (int y=1; y<height-1; ++y) {
        for (int i=y*width+1; i<(y+1)*width-1; ++i) {
            // Vorticity confinement preserves small rolls lost to interpolation.
            float dx = std::abs(curl[i+1]) - std::abs(curl[i-1]);
            float dy = std::abs(curl[i+width]) - std::abs(curl[i-width]);
            float f = 0.18f * curl[i] / std::sqrt(dx*dx + dy*dy + 0.0001f);
            Cell& c = air[i];
            c.u = std::clamp(c.u - 0.5f*(pressure[i+1]-pressure[i-1]) + f*dy, -3.0f, 3.0f);
            c.v = std::clamp(c.v - 0.5f*(pressure[i+width]-pressure[i-width]) - f*dx, -1.0f, 4.0f);
        }
    }
}

void Fire::shedCinders(const hearth::Stack& previous) {
    if (sparkRate<=0) return;
    for (int i=0; i<Burn::capacity; ++i) {
        const auto& log=stack.logs[i];
        if (log.age>=1 || log.age<0.04f) continue;
        // A slipping piece dislodges more embers than undisturbed bark.
        // Scale by distance so changing the burn rate doesn't multiply a burst.
        float loss=previous.logs[i].y-log.y;
        if (random()>sparkRate*(0.0005f*intensity+0.64f*loss)) continue;
        float along=(0.09f+0.27f*random())*log.length;
        if (log.sine<0) along=-along;
        float x=log.x+along*log.cosine;
        float y=log.y+along*log.sine+log.radius*(0.55f*random()-0.2f);
        // Skip hidden parts of the rear layer.
        if (i<2 && y<=stack.sourceHeight(1,x)) continue;
        int count=1+int(random()*3);
        for (int j=0; j<count && particles.size()<128; ++j) {
            float life=0.38f+0.45f*random();
            particles.push_back({x*width/hearth::width+random()-0.5f,
                y*height/hearth::height,0.39f*(random()-0.5f),-0.14f*random(),
                life,life,1.4f+2.2f*random(),true});
        }
    }
}

void Fire::driftSparks() {
    for (auto& s : particles) {
        if (s.cinder) {
            // Dense fragments fall through the updraft and cool in the ash.
            s.vy-=0.12f;
            s.x+=s.vx;
            s.y+=s.vy;
            if (s.y<=8) {
                s.y=8;
                s.vx*=0.35f;
                s.vy=s.vy<-0.65f ? -0.17f*s.vy : 0;
            }
            s.life-=step;
            continue;
        }
        Cell c = sample(s.x,s.y);
        s.vx = mix(s.vx, c.u, 0.075f) + 0.065f*(random()-0.5f);
        s.vy = mix(s.vy, c.v*0.75f, 0.045f) - 0.015f;
        s.x += s.vx;
        s.y += s.vy;
        s.life -= step;
    }
    particles.erase(std::remove_if(particles.begin(), particles.end(),
        [](const Spark& s) { return s.life <= 0 || s.y >= height || s.y < 0; }), particles.end());

    if (burn.sinceDust<0.16 && sparkRate>0) {
        // A loose handful fans out and falls into the draft before catching.
        int n=int(4*sparkRate+random());
        for (int i=0;i<n && particles.size()<128;++i) {
            float life=0.15f+0.17f*random();
            particles.push_back({width*(0.34f+0.19f*random()),height*(0.55f+0.15f*random()),
                0.35f+random()*2.1f,-0.35f-1.1f*random(),life,life,0.75f+random(),true});
        }
    }
    if (burn.sinceDust<1.6 && sparkRate>0) {
        int n=int(3.2f*flare(float(burn.sinceDust))*sparkRate+random());
        for (int i=0;i<n && particles.size()<128;++i) {
            float x=width*(0.5f+0.48f*(random()-0.5f));
            float life=0.26f+0.65f*random();
            float y=stack.sourceHeight(1,x*hearth::width/width)*height/hearth::height;
            particles.push_back({x,y,
                (x/width-0.5f)*3+random()-0.5f,1.1f+random()*1.9f,life,life,0.6f+random()*1.4f});
        }
    }
    if (random() < 0.27f * intensity * sparkRate) {
        const Vent& vent = vents[rng() % std::size(vents)];
        int n = random() < 0.07f ? int(4 + random()*12) : 1;
        for (int i=0; i<n && particles.size()<128; ++i) {
            float life = 0.42f + random()*1.66f;
            particles.push_back({vent.x * width / hearth::width + random()*7-3.5f,
                sourceHeight(vent,stack), gust + random()*1.2f-0.6f, 0.6f+random()*1.7f,
                life, life, 0.59f+random()*1.47f});
        }
    }
}

void Fire::advance() {
    ++tick;
    burnTime += step * intensity;
    auto previous=stack;
    stack.update(burnTime,burn);
    advect();
    inject();
    project();
    driftSparks();
    shedCinders(previous);
    if (!chemistry.empty() || dyeLeft || roomTint[3]>0 || !colored.empty()) advanceColors();
}

void Fire::setChemistry(const Chemistry& value) {
    chemistry=value;
    for (int k=0; k<Chemistry::kinds; ++k) {
        if (chemistry.charges[k].serial==seen[k]) continue;
        seen[k]=chemistry.charges[k].serial;
        burst[k]=0;
        handful[k]=true;
    }
}

float Fire::colorRandom() { return float(colorRng() >> 8) * (1.0f / 16777216.0f); }

void Fire::advanceColors() {
    if (dye.empty()) {
        dye.assign(count,{});
        dyeNext.assign(count,{});
    }
    for (auto& b : burst) b+=float(step);
    advectDye();
    injectDye();
    driftColors();
    // The hearth reflects the average color on the coals. Ease it in and out.
    float target[3]{}, weight=0, cover=0;
    for (int k=0; k<Chemistry::kinds; ++k) {
        float s=chemistry.strength(k);
        const auto& kind=Chemistry::table[k];
        for (int j=0; j<3; ++j) target[j]+=s*kind.weight*kind.hue[j];
        weight+=s*kind.weight;
        cover+=s;
    }
    cover=std::min(1.0f,cover);
    for (int j=0; j<3 && weight>0; ++j) {
        target[j]/=weight;
        roomTint[j]=roomTint[3]<0.01f ? target[j] : mix(roomTint[j],target[j],0.03f);
    }
    roomTint[3]=mix(roomTint[3],cover,0.03f);
    if (cover==0 && roomTint[3]<0.002f) roomTint[3]=0;
}

void Fire::advectDye() {
    // Follow the same air as the gas. Without fresh chemicals, clear quickly.
    const float keep=chemistry.empty() ? 0.94f : 0.996f;
    float peak=0;
    for (int y=0; y<height; ++y) {
        for (int x=0; x<width; ++x) {
            int i=y*width+x;
            float sx=std::clamp(x-air[i].u,0.0f,width-1.001f);
            float sy=std::clamp(y-air[i].v,0.0f,height-1.001f);
            int j=int(sy)*width+int(sx);
            float tx=sx-int(sx), ty=sy-int(sy);
            auto lerp=[](const Dye& a,const Dye& b,float t) {
                return Dye{mix(a.r,b.r,t),mix(a.g,b.g,t),mix(a.b,b.b,t),mix(a.a,b.a,t)};
            };
            Dye d=lerp(lerp(dye[j],dye[j+1],tx),lerp(dye[j+width],dye[j+width+1],tx),ty);
            d={d.r*keep,d.g*keep,d.b*keep,d.a*keep};
            peak=std::max(peak,d.a);
            dyeNext[i]=d;
        }
    }
    dye.swap(dyeNext);
    dyeLeft=peak>0.004f;
}

void Fire::injectDye() {
    // Each charge colors the gas rising from its part of the bed. More scoops
    // cover more of the coals. A fresh throw flashes as the crystals catch.
    struct Patch { float x, half, weight, flash; const float* hue; };
    std::array<Patch,Chemistry::kinds> patches{};
    int n=0;
    for (int k=0; k<Chemistry::kinds; ++k) {
        const auto& c=chemistry.charges[k];
        if (c.scoops<=0) continue;
        float s=chemistry.strength(k);
        patches[n++]={c.x,float(240+180*c.scoops),s*Chemistry::table[k].weight,
                      s*flare(burst[k]),Chemistry::table[k].hue};
    }
    float t=float(seconds());
    for (int x=0; x<width; ++x) {
        float px=(x+0.5f)*hearth::width/width;
        float total=0, flash=0, share=0, color[3]{};
        for (int k=0; k<n; ++k) {
            const auto& p=patches[k];
            float reach=1-ramp(0.55f,1.0f,std::abs(px-p.x)/p.half);
            float w=p.weight*reach;
            total+=w;
            flash+=p.flash*reach;
            // Where colors overlap, separate tongues alternate along the bed.
            // The strongest color wins instead of blending into gray.
            if (n>1) w*=0.55f+0.45f*std::sin(px*0.03f+2.4f*k+0.5f*t);
            float d=w*w*w*w;
            share+=d;
            for (int j=0; j<3; ++j) color[j]+=d*p.hue[j];
        }
        float cover=0.5f*std::min(1.0f,total)+0.5f*std::min(1.0f,flash);
        if (share>0) for (auto& v : color) v*=cover/share;
        float source=std::max(stack.sourceHeight(0,px),stack.sourceHeight(1,px));
        int top=std::min(height,int(source*height/hearth::height)+4);
        for (int y=0; y<top; ++y) {
            Dye& d=dye[y*width+x];
            d={mix(d.r,color[0],0.08f),mix(d.g,color[1],0.08f),mix(d.b,color[2],0.08f),
               mix(d.a,cover,0.08f)};
        }
    }
}

void Fire::driftColors() {
    for (auto& c : colored) {
        auto& s=c.spark;
        if (s.cinder) {
            // Crystals fall through the updraft like the sawdust.
            s.vy-=0.12f;
            s.x+=s.vx;
            s.y+=s.vy;
            if (s.y<=8) {
                s.y=8;
                s.vx*=0.35f;
                s.vy=0;
            }
        } else {
            Cell cell=sample(s.x,s.y);
            s.vx=mix(s.vx,cell.u,0.075f)+0.065f*(colorRandom()-0.5f);
            s.vy=mix(s.vy,cell.v*0.75f,0.045f)-0.015f;
            s.x+=s.vx;
            s.y+=s.vy;
        }
        s.life-=step;
    }
    colored.erase(std::remove_if(colored.begin(),colored.end(),[](const ColorSpark& c) {
        return c.spark.life<=0 || c.spark.y>=height || c.spark.y<0;
    }),colored.end());

    constexpr size_t limit=48;
    for (int k=0; k<Chemistry::kinds; ++k) {
        const auto& charge=chemistry.charges[k];
        float lx=charge.x*width/hearth::width;
        if (handful[k]) {
            handful[k]=false;
            // A handful of crystals arcs into the coals before catching.
            int count=int(6*sparkRate+colorRandom());
            for (int i=0; i<count && colored.size()<limit; ++i) {
                float life=0.2f+0.18f*colorRandom();
                colored.push_back({{lx-26+12*colorRandom(),height*(0.5f+0.12f*colorRandom()),
                    0.5f+1.6f*colorRandom(),-0.3f-0.9f*colorRandom(),life,life,
                    0.75f+colorRandom(),true},k});
            }
        }
        if (charge.scoops<=0) continue;
        int count=burst[k]<1.6f ? int(2.6f*flare(burst[k])*sparkRate+colorRandom())
                                : int(colorRandom()<0.03f*chemistry.strength(k)*sparkRate);
        float spread=float(240+180*charge.scoops)*width/hearth::width;
        for (int i=0; i<count && colored.size()<limit; ++i) {
            float x=std::clamp(lx+(colorRandom()-0.5f)*spread,1.0f,width-2.0f);
            float life=0.26f+0.65f*colorRandom();
            float y=stack.sourceHeight(1,x*hearth::width/width)*height/hearth::height;
            colored.push_back({{x,y,colorRandom()-0.5f,1.1f+1.9f*colorRandom(),life,life,
                0.6f+1.4f*colorRandom()},k});
        }
    }
}

const std::uint8_t* Fire::tint() {
    tintPixels.resize(count*4);
    if (dye.empty()) {
        std::fill(tintPixels.begin(),tintPixels.end(),0);
        return tintPixels.data();
    }
    for (int i=0; i<count; ++i) {
        const auto& d=dye[i];
        tintPixels[4*i]=byte(d.r);
        tintPixels[4*i+1]=byte(d.g);
        tintPixels[4*i+2]=byte(d.b);
        tintPixels[4*i+3]=byte(d.a);
    }
    return tintPixels.data();
}

const Fire::Pixels& Fire::texture() {
    // One byte per depth plane. A separable exponential blur in the alpha
    // channel supplies indirect light without a large GPU blur pass.
    for (int i=0; i<count; ++i) {
        const auto& g = air[i].gas;
        for (int j=0; j<3; ++j) pixels[4*i+j] = byte(g[j]);
        glow[i] = g[0] + 0.88f*g[1] + 0.5f*g[2];
    }
    auto blur = [this](int base, int step, int length) {
        for (int n=1, i=base+step; n<length; ++n, i+=step)
            glow[i] = mix(glow[i-step],glow[i],0.095f);
        for (int n=length-2, i=base+n*step; n>=0; --n, i-=step)
            glow[i] = mix(glow[i+step],glow[i],0.095f);
    };
    for (int y=0; y<height; ++y) blur(y*width,1,width);
    for (int x=0; x<width; ++x) blur(x,width,height);
    for (int i=0; i<count; ++i) pixels[4*i+3] = byte(glow[i]*2.3f);
    return pixels;
}
