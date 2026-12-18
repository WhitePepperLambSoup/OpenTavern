// The running game: the simulation on its own thread, and a front end (camera, pointer, touch, pad) shared by PC and Switch.
#pragma once
#include "sound.h"
#include "ui.h"
#include <atomic>
#include <mutex>
#include <thread>
#include "worker.h"

double nowMs();

namespace brain { struct Brain; }
class Game {
public:
    Host h;                                                     // only the simulation touches it once start() has been called
    SceneMaker maker;
    Sound sound;
    std::atomic<bool> quit{false}, looksReady{false}, running{false}, failed{false};
    std::atomic<float> speed{1};
    std::atomic<int> behind{0};                                 // ms of game time the simulation is late
    std::string error;
    std::function<void(const std::string &)> note;              // log line, any thread

    void start(const std::string &work, const std::string &src);      // load and run in the background
    bool loadNow(const std::string &work, const std::string &src);
    bool autoCamera = false;                                    // press the map's own "camera moves by itself" button once it is there
    void stepNow(int ms);                                       // without a thread: for unattended checks
    void stop();
    std::atomic<bool> renewing{false};                          // another match is asked for and being made ready
    std::atomic<int> match{0};                                  // how many there were before
    std::atomic<int> level{3};                                  // the computer players: 0 easy, 1 normal (the written rules), 2 hard, 3 expert (the trained network)
    std::atomic<int> picture{1}, effects{1};                    // the player's choice: picture 0 smooth, 1 standard, 2 sharp, 3 finest; effects 0 few, 1 standard, 2 many
    std::atomic<bool> canThink{false};                          // brain.net is there and fits the map: hard and expert can be had
    void setLevel(int n);                                       // from now on, and remembered
    void setLook(int picture, int effects);                     // remembered; the front shows it
    void post(std::function<void(Host &)> f) { std::lock_guard<std::mutex> l(m); todo.push_back(std::move(f)); }
    bool scenes(SceneP &was, SceneP &is) { std::lock_guard<std::mutex> l(m); was = a; is = b; return (bool)b; }

private:
    Worker th;
    std::mutex m;
    std::vector<std::function<void(Host &)>> todo;
    SceneP a, b;
    std::string from, scripts;
    std::shared_ptr<brain::Brain> mind;                         // the trained computer player
    bool steer = false;
    void again();
    void levelOptions(Host &h, int n);
    void readSettings();
    void writeSettings();
    void commands();
    void camera();
    void publish();
    void loop();
};

struct Touch { int id; float x, y; };
struct Input {                                                  // what happened since the last frame, in pixels of the picture
    float mx = 0, my = 0;                                       // mouse place, when the mouse is in use
    bool mouse = false, left = false, right = false;            // buttons as they are now
    float wheel = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0;                       // sticks, -1..1, up is positive
    enum { A = 1, B = 2, X = 4, Y = 8, L = 16, R = 32, ZL = 64, ZR = 128, PLUS = 256, MINUS = 512, LS = 1024, RS = 2048, LEFT = 4096, RIGHT = 8192, UP = 16384, DOWN = 32768 };
    int pad = 0;                                                // pad buttons as they are now
    std::vector<Touch> touch;
    std::vector<int> keys;                                      // map hotkeys pressed in this frame, as the script numbers them
    bool back = false;                                          // the phone's own key for going back
    bool taken = false;                                         // the system wants the fingers for itself: what they began does not count
};

class Front {
public:
    Game &g;
    Render r;
    Ui ui;
    Pak pak;
    Camera cam;
    float zoom = 1;                                             // the player's own zoom on top of the map's camera
    float px = 640, py = 360;                                   // pointer
    bool showPointer = false, cursor = false;
    float wide = 1280, high = 720;
    bool leave = false;                                         // the player wants to quit
    explicit Front(Game &game) : g(game) {}
    bool init(const std::string &pakFile, GetProc gp, std::string &err, const std::function<void(float)> &progress);
    void frame(const Input &in, int W, int H, float dt);       // reacts to the input and draws
    void draw(const Scene &was, const Scene &is, float u, int W, int H);
    void press(float x, float y, bool second, bool finger = false);                  // a finished click or tap; second: the right button
    int units() const { return r.drawn; }

private:
    int wasPad = 0, hold = 0, hovered = 0, match = 0, sure = 0, downHit = 0;
    bool sawEnd = false;
    double renewAt = 0;
    double holdAt = 0;
    void jump(int dir);                                         // pointer to the next thing in that direction
    void padKeys(int pad, double ms);
    bool wasL = false, wasR = false, dragging = false, longDone = false, own = false;
    float sx = 0, sy = 0, lastX = 0, lastY = 0, pinch = 0, ox = 0, oy = 0;
    double downAt = 0, ownAt = 0;
    int fingers = 0;
    int looked[2] = {-1, -1};                                   // the picture quality and effects the renderer was set to
    void pan(const Scene &s, float dx, float dy);
};
