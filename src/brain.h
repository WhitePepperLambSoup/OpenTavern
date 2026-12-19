// A small trained network that plays the shopping phase for computer players. Reads the script's own variables, names one action,
// the script carries it out with the map's functions. Plain C++, the same numbers on PC and console.
#pragma once
#include "host.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace brain {

enum { SLOTS = 29, BOARD = 1, SHOP = 8, STORED = 16, OPTION = 22, CF = 32, GF = 56, UPS = 6, ACTIONS = 64 };     // places: 0 everything general, 1-7 board, 8-15 shop, 16-21 stored, 22-28 offered choices
enum { A_END = 0, A_TAVERN = 1, A_REFRESH = 2, A_LOCK = 3, A_SKIP = 4, A_HERO = 5, A_BUY = 8, A_STORE = 16, A_ENTER = 24, A_SELLSTORED = 30, A_SELL = 36, A_UPGRADE = 43, A_PLACE = 50, A_CHOOSE = 57 };

// What a player sees at one moment, in numbers.
struct Seen {
    uint64_t may = 0;                            // actions the rules allow now
    uint32_t there = 0;                          // places that hold something
    uint8_t card[SLOTS] = {};                    // name of the card, upgrade or choice, as a number; place 0: the hero
    uint8_t ups[8][UPS] = {};                    // upgrades of the cards on the board
    float f[SLOTS][CF] = {};
    float g[GF] = {};
};

// Where the script keeps things.
struct Map {
    explicit Map(Host &h);
    Host &h;
    std::unordered_map<std::string, int> at;                                     // readable name -> place in memory
    int var(const char *name);                                                   // -1 when the map has no such variable
    int field(const char *type, const char *name, int *size = nullptr);
    // fields of a card, of a choice
    int cardSize, cIndex, cName, cRace, cStar, cEffects, cEffect, cUnits, cUnit, cGhost, cIdent, cGold, cVoid, cCustom[6], cPlace;
    int boxSize, bOptions, bCount, bBelow, optSize, oKind, oWhom, oValue, oTitle, oMouse, upSize, uName, heroSize, hId;
    int board, cards, shop, boxes, box, shown, placing, placeSet, money, gas, level, levelCost, gasCost, limit, life, hero, heroes, banned, heroOff, freeRefresh, refreshCost, locked, stopRefresh, queue, outcome, round, phase, rank, ups, extra, lastLoss, number;
    bool good = true;
    std::set<int> active;                                                        // heroes with a skill that is used by hand
    int opt(const char *name) const;                                             // like var(), but -1 and no fault when the map has no such name
    int cIdent2 = -1, cSpecial = -1, bTrig = -1, adunSize = 0, adunKind = -1, adunValue = -1, adunCost = -1;     // more fields, for the rules for heroes
    int32_t m(int a) const { return h.vm.mem[a]; }
    int cardOf(int p, int i) const { return board + (p * 8 + i) * cardSize; }
    int templ(int t) const { return cards + t * cardSize; }
    int offer(int p, int i) const { return shop + p * 15 + i; }
    int cost(int32_t unit);                                                      // minerals and gas of one unit
    int worth(int card);                                                         // what all units of a card cost
    int total(int p);
    std::unordered_map<int32_t, int> costs;
};

struct Net {
    int d = 0, heads = 0, layers = 0, ff = 0;
    std::vector<std::string> names;
    std::unordered_map<std::string, int> id;                                     // 0 = unknown
    std::vector<float> w;                                                        // all numbers, the parts below point into it
    const float *emb, *heroEmb, *placeEmb, *kindEmb, *upEmb, *cardIn, *cardB, *glob, *globB, *headG, *headGB, *headS, *headSB, *headK, *headKB, *headB, *headBB, *headO, *headOB, *ln, *lnB;
    struct Layer { const float *ln1, *ln1b, *qkv, *qkvb, *out, *outb, *ln2, *ln2b, *f1, *f1b, *f2, *f2b; };
    std::vector<Layer> l;
    bool load(const std::string &file);
    bool load(const std::vector<uint8_t> &file);
    void run(const Seen &s, float logits[ACTIONS]) const;                        // only allowed actions get a number above -1e8
};

struct Player {                                                                  // what is remembered between two decisions
    int steps = 0, refreshes = 0, round = -1, was[8] = {}, grew[8] = {}, lifeLost = 0, life = 0, outcome = 0;
    int32_t stood[8] = {};
    uint64_t stuck = 0, state = 0;                                               // actions that did nothing since the last change
    int last = -1;
    bool heroOpen = false, heroDone = false;                                     // a hero skill that was used and changed nothing is not used a second time in a round
    int heroUses = 0;
    uint64_t heroState = 0, boxState = 0, tried = 0;                             // choices that led nowhere while nothing else changed
    int same = 0;
    int ruleRound = -1, ruleUses[3] = {}, ruleHero = 0, ruleAim = 0, ruleWhen = 0, ruleMoney = 0, picks = 0;     // the rules for heroes: uses in this round, the use still being judged
    uint32_t ruleFailed[3] = {};                                                 // per hero, targets (bit 0: none) that changed nothing in this round
    uint64_t ruleState = 0, ruleKey = 0, ruleNo[3] = {};                         // a use on a card that did nothing: not again until that card or the tavern changes
    bool ruleOpen = false, ruleFirst = false;
};

struct Brain {
    explicit Brain(Host &h);
    Host &h;
    Map map;
    std::vector<std::shared_ptr<Net>> nets;                                      // ai.N.net = which one, 0 = none
    Player pl[16];
    uint32_t dice = 1;
    int thoughts = 0; double spent = 0, longest = 0;                             // how many decisions and their time in ms, for the log
    std::function<void(int p, const Seen &, int action, float logp, int told)> onStep;         // training listens here; told: 0 chosen by the network, 1 by the written rules, 2 forced
    std::function<int(int p, const Seen &)> force;                                              // training can prescribe an action, -1 = none
    int think(int p, int net, double heat);
    void told(int p, int action);
    // Written rules for the heroes' skills, on every level of play; the network leaves the skills to them (ai.hero=0: the old way)
    int hero(int p, int when, int card);                                         // when: 0 any time, 1 before the turn ends, 2 before card is sold; 0 = nothing, else hero + 8 * card to select
    int pick(int p);                                                             // answer to a question a hero's skill asks: 0 none, -1 the button below, else the choice
    bool heroRules(int p);
    bool ruled(int p, int heroId);                                               // its skill is left to the rules for heroes, not to the network
    bool netPlays(int p);
    int option(int p, const char *key, int def);                                 // ai.<p>.<key>, else ai.<key>, as EngineOption reads them
    const std::string &heroName(int heroId);
    void judge(int p, int effect);                                               // the last use of the rules: 0 changed nothing, 1 did something, 2 the round ended first
    std::function<void(int p, int round, int k, int aim, int when, int effect, int money)> onHero;   // tests listen here
    int rulesOn[16] = {};                                                        // 0 not read yet, 1 off, 2 on
    std::unordered_map<int, std::string> heroNames;                              // hero number -> its name in the script
    void see(int p, Seen &s, const Net *names);
    void news(int p);                                                            // a new round: what has grown, how the last fight went
    void reset() { for (auto &x : pl) x = Player(); for (auto &r : rulesOn) r = 0; }
    std::unordered_map<int32_t, int> ids;                                        // interned text -> name number
    const Net *idsOf = nullptr;
    int nameId(int32_t text, const Net *n);
};

// Offers NetThink and NetTold to the script. Without a file of weights NetThink says -1 and the written rules play.
std::shared_ptr<Brain> attach(Host &h);

}
