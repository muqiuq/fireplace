#pragma once

#include <array>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

// The sky behind the triumph: the Earth from photographs of satellites, the Moon, the Milky Way
// and galaxies, all drawn live from pictures in assets/space. A thread reads the pictures, and
// everything else belongs to the thread that draws.
class Space {
public:
    // Small pictures save memory on a small computer.
    Space(const std::string& folder,bool small);
    ~Space();
    Space(const Space&)=delete;
    Space& operator=(const Space&)=delete;
    // Hands one more picture to the graphics card, if there is one. True once all of them are there.
    bool prepare();
    void finish();

    // Distances are in radii of the Earth. X is east, Y is north and Z is up, seen from the
    // Aletsch glacier in the Alps, which is the origin.
    struct Camera {
        double height=1;
        double south=0, east=0;                     // How far it stands from the glacier, as an angle
        double tilt=0, heading=0;                   // From straight down towards the horizon, and from north
    };
    struct Sky {
        Camera camera;
        float clouds=1, stars=1, time=0;
        std::array<float,4> moon{0,0,0,0};          // As the camera sees it: right, up, ahead, and its radius
        std::array<float,3> sun{0,0,-1};            // The same, as a direction
        float glare=0, streaks=0, streaked=0;
    };
    struct Cosmos {
        float time=0, beat=0;
        float galaxy=0, size=1, tilt=0, spin=0, x=0, y=0;   // The Milky Way on the screen
        float fromX=.5f, fromY=.5f;                         // The place in its picture that lies there
        float deep=0, flight=0;                             // Galaxies, and how far we have come
        std::array<float,3> tint{1,1,1};
        float streaks=0, streaked=0;
        float egg=0, eggX=0, eggY=0, others=0, orbit=0;     // The universe is in an egg, and there are more
    };
    // For a small computer: how long the last picture took. The sky gets coarser until it is fast enough.
    void pace(double seconds);
    void draw(const Sky& sky,float aspect);
    void draw(const Cosmos& cosmos,float aspect);
    // In a rectangle, from -1 to 1. Noise is a tile that repeats.
    void flame(float x,float y,float halfW,float halfH,float time,float seed,float strength,unsigned noise);
private:
    enum Picture { Alps, Wide, Europe, Earth, Maps, Moon, Band, Galaxy, Deep, Count };
    struct Image { std::vector<unsigned char> pixels; int width=0, height=0; };
    std::array<Image,Count> images;
    std::array<unsigned,Count> textures{};
    std::atomic<int> read{0};
    std::string failure;                            // Read it only after the last picture
    int uploaded=0;
    std::thread reader;
    unsigned sky=0, cosmos=0, fire=0, array=0, buffer=0;
    bool small=false;
    double slow=0;
    int counted=0, share=4;                         // Quarters of the full width
    unsigned copy=0, canvas=0, canvasTexture=0;
    int canvasWidth=0, canvasHeight=0;
    void fill();
    void bind(unsigned program,const char* name,int unit,Picture picture);
};
