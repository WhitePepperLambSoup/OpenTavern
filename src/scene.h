// A picture of the game at one moment. The simulation makes one after every step; drawing and input read only these,
// so a busy script never holds up the screen.
#pragma once
#include "battle.h"
#include <atomic>
#include <unordered_set>

struct SUnit {
    int id = 0, look = -1, team = 0, owner = 0;
    float x = 0, y = 0, h = 0, face = 0, scale = 1, radius = .5f, age = 0;    // age: ms since the animation began
    char anim = 's';                                                            // s stand, w walk, a attack, d death
    float life = 0, lifeMax = 0, shield = 0, shieldMax = 0, energy = 0, energyMax = 0;
    bool selected = false, air = false, flash = false, noDraw = false;
    float alpha = 1, tint[3] = {1, 1, 1};
    uint32_t rgb = 0;                                                           // team colour as a colour, 0 = by player
    std::string act;                                                            // an animation the script asked for
};
// A model that is not a unit: put up by the script, fixed to a unit by a behaviour, or left by an effect.
struct SThing { int64_t id = 0; int look = -1, team = 0, unit = 0; char spot = 0; float x = 0, y = 0, h = 0, face = 270, scale = 1, alpha = 1, age = 0, tint[3] = {1, 1, 1}; uint32_t rgb = 0; bool loop = true, ground = true; std::string act;
                bool beam = false; int aim = 0; float tx = 0, ty = 0, th = 0; };    // a beam reaches from unit to aim or from place to place
struct SMissile { int id, look, team; float x, y, h, dir; };
struct SUi {
    int control = 0, type = 0, unit = 0, imageType = 0, blend = 0, owner = 0;   // owner: the dialog
    float x = 0, y = 0, w = 0, h = 0, alpha = 1, value = 0, rot = 0;            // with unit set: relative to that unit's place on screen
    uint32_t color = 0;
    bool enabled = true, grey = false, tiled = false;
    std::string image, hover, text, style, tip;
    std::vector<std::string> items;                                             // of a list
    int chosen = 0;
    float zoom = 1;                                                             // how much larger than the map has it
};
struct STag { std::string text; float x, y, h; int unit; uint32_t color; };
struct Scene {
    int64_t t = 0;
    double real = 0;                                  // when it was published, ms
    float cx = 84, cy = 124, dist = 34, pitch = 56, yaw = 90, fov = 27.8f, lift = 0, fade = 0;
    bool world = true, locked = false, bounded = false;
    float bound[4] = {};
    int camSeq = 0, human = 1;
    uint64_t frames = 0;
    int ended = 0, life[9] = {}, place[9] = {};       // the match: how it went for the player; by player, what is left of their life and where they came in
    std::string light = "UmojaEx3";
    std::vector<SUnit> units;                         // by id
    std::vector<SMissile> missiles;
    std::vector<SThing> things;
    std::vector<SUi> ui;                              // back to front
    std::vector<STag> tags;
    std::vector<Msg> msgs;
    const SUnit *unit(int id) const;
};
using SceneP = std::shared_ptr<const Scene>;

struct SceneMaker {
    std::atomic<bool> enlarge{false};                 // the screen is small: larger buttons
    std::atomic<int> shapeW{16}, shapeH{9};           // of the picture: corners are where the screen has them
    void widen(Scene &s) const;
    void spread(Scene &s) const;                                // room for the two army values between the faces
    void forget() { sparks.clear(); held.clear(); cache.clear(); auras.clear(); tintOf.clear(); shieldWas.clear(); }       // before another match
    std::unordered_map<std::string, int> looks;       // unit type, "a:"actor, "m:"model or file name -> appearance, filled by the renderer
    std::vector<float> length;                        // of each appearance as an effect, ms
    std::unordered_map<int32_t, int> cache;
    int missileIds = 1 << 24;
    // what effects, behaviours and deaths look and sound like; read from the pack
    std::vector<float> wide, base;                    // of unit appearances: radius of the selection ring, size of the model
    struct Fx { std::string launchSound, hitSound; int launch = -1, hit = -1; };
    struct Link { char at; std::string only, sound; int look; float size = 1, fit = 0; int inherit = 0; char spot = 0; bool once = false, hold = false; };      // hold: stays while the effect goes on. fit: times the width of who wears it
    struct Beam { char style; int look; };
    std::unordered_map<std::string, std::vector<Beam>> beams;                   // by effect
    std::unordered_map<int64_t, SThing> held;                                   // beams that last as long as their effect
    struct Death { std::string sound, voice, say; int body = -1; };
    std::unordered_map<std::string, Fx> fx;
    std::unordered_map<std::string, std::vector<Link>> links;                   // "B:name:On"
    std::unordered_map<std::string, std::string> castAnim;                      // "abil:Cast:unit type" -> the animation the caster plays (spell, attack, work, birth)
    struct Spell { std::string act; int64_t at = 0; bool hold = false; };
    std::unordered_map<int, Spell> spellOf;                                     // unit -> the cast it is showing
    std::unordered_map<std::string, Death> deaths;
    std::unordered_map<int32_t, const std::vector<Link> *> auras;               // behaviour -> models worn while it lasts
    struct Tint { std::string only; float rgb[3]; };
    std::unordered_map<std::string, std::vector<Tint>> tints;                   // the colour a behaviour gives the unit that has it
    std::unordered_map<int32_t, const std::vector<Tint> *> tintOf;
    struct Plate { int look = -1, ripple = -1; float lo = 0, hi = 0, weak = 0, strong = 0; };      // how shields light up when hit: turned to the blow, the same without a ripple, all around; radius and blow limits
    Plate plates[3];
    std::unordered_map<std::string, int> shieldHit;                             // blow -> which of the plates
    std::vector<float> shieldWas;                                               // shields of each unit at the last picture
    std::unordered_set<std::string> quiet;                                      // missiles the game shows nothing of
    std::unordered_map<std::string, int> trail;                                 // missile -> beam from it to what it flies at
    struct Spark { SThing t; int64_t t0; float len; bool hold = false; };
    std::vector<Spark> sparks;
    float reach = 45;                                                           // effects further from the view centre are left out
    size_t sparksMost = 400;                                                    // one-shot effect models at a time
    int64_t ids = 1ll << 40;
    void load(const std::function<std::string(const char *)> &text);
    void listen(Host &h);                             // hook into the rules
    void spark(Host &h, int look, double x, double y, float hgt, float face, int unit, int team, float scale = 1, char spot = 0);
    float size(Host &h, const Link &k, int unit);
    void speak(Host &h, int unit);                    // what a unit says when it is selected
    std::shared_ptr<Scene> make(Host &h);
};
