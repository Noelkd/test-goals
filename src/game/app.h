#pragma once
// Application: world-generator editor (with live progress) + game client (player, HUD, guild UI).
#include <atomic>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "audio/soundscape.h"
#include "combat/skirmish.h"
#include "game/render.h"
#include "myth/realm.h"
#include "game/sprites.h"
#include "raylib.h"
#include "sim/crowd.h"
#include "sim/sim.h"
#include "wild/birds.h"
#include "wild/herds.h"
#include "wild/town_animals.h"
#include "wild/wildlife.h"

struct AppOptions {
  std::string assets;
  std::string paramsFile;
  std::string demoDir;        // if set: scripted screenshots then exit
  uint32_t seed = 0;
  bool hasSeed = false;
  bool autoGenerate = false;  // generate and play immediately
  bool fight = false;         // ... and start face to face with an outlaw
  std::string wild;           // ... or near a wild animal of this kind
  bool manor = false;         // ... or before the manor of the town
  int days = 0;              // that pass before the start
  bool planning = false;      // ... or at the town hall, with the plans of the town
  std::string myth;           // ... or near a goblin, orc, dwarf, werewolf, vampire, unicorn or treant
  std::string pet;            // ... or near a stray cat, dog or mouse
  std::string at;             // ... or at a sight of the island: see App::startAtPlace
  int hour = -1;              // of the day to start at there
  int dayOfYear = -1;         // to start on, 0 = the first of March
  float zoom = 1;             // a spyglass: how much larger things look
  bool spin = false;          // turn round once, print how long the frames took and exit
  std::string shot;           // take a picture there, write it to this file and exit
  int width = 1440, height = 860;
};

// Screen dimensions passed to the App::draw* overlay helpers (distinct from a screen-space
// Rectangle, which is what ui::* widgets take).
struct ScreenSize {
  float w = 0, h = 0;
};

class App {
 public:
  int run(int argc, char** argv);

 private:
  enum class Scene { Editor, Game };
  enum class Modal { None, Guild, Map, Pause, Help, Market, Board, Talk, Family, Parley, Court, Planning, Pet, Papers, Pack };

  struct GenJob {
    std::thread thread;
    std::atomic<int> progress{-1};
    std::atomic<bool> running{false};
    std::atomic<bool> done{false};
    std::atomic<bool> ok{false};
    std::atomic<bool> playAfter{false};
    std::mutex mu;
    std::string status;
    std::vector<uint8_t> previewRgb;
    int previewSize = 0;
    std::string err;
    WorldParams params;
    double t0 = 0, t1 = 0;
  };
  struct Toast {
    std::string text;
    double t0 = 0;
    int level = 0;
  };

  // lifecycle
  void init();
  void spin();
  void shutdown();
  void update();
  void draw();

  // editor scene
  void updateEditor(float dt);
  void drawEditor();
  void drawEditorPreview(Rectangle area);
  void startGeneration(bool thenPlay);
  void pollGeneration();
  bool generating() const { return gen_ && gen_->running.load(); }
  void loadParamsFile(const std::string& path);
  void randomiseSeed();

  // game scene
  void enterGame();
  void openEditorFromGame();
  void updateGame(float dt);
  void updatePlayer(float dt);
  void updateCamera();
  void interact();       // the villager in front of the player, or else the place
  bool interactPlace();  // guild hall or market stall
  // talking to villagers (talk.cpp)
  bool startTalk();
  void leaveTalk();
  void updateTalk();
  void drawTalkPanel(ScreenSize screen);
  struct TalkLine { bool player; std::string text; };
  struct TalkChoice { std::string text; bool enabled, primary; };
  // The panel of any conversation; returns the choice that was clicked, or -1.
  int talkPanel(ScreenSize screen, const std::string& name, const std::string& who, const std::vector<TalkLine>& log, const std::vector<TalkChoice>& choices, PersonId person = kNoPerson);  // person: a villager, with a family to look at
  void lookAtSpeaker(Vec2 at, float ground, float height);
  void drawTalkMark();
  void drawErrandLine();
  void drawErrandMark(Rectangle map, Vec2 origin, float scale);  // origin: world position of the map's corner
  bool demoTalk();
  // family tree (family_view.cpp): over a conversation, or on its own
  void openTree(PersonId of);
  void updateTree();
  void drawFamilyTree(ScreenSize screen);
  std::string familyLine(PersonId of) const;  // "42 years · married to Wren · 3 children"
  void familyToasts();                        // what has befallen the player's acquaintances
  PersonId tree_ = kNoPerson;
  std::vector<PersonId> treeBack_;
  int32_t familyDay_ = -1;
  Conversation talk_;
  void drawGame();
  void drawHud();
  void drawCourtPanel(ScreenSize screen);
  void drawRule(float x, float& y, float width);
  void drawHouses(float x, float& y, float width);  // the noble house of the town (court_view.cpp)
  void updateNews();                       // tells the player what the lord has done
  void startAtManor();
  int courtSeat_ = -1;
  int32_t newsSeen_ = 0;                   // sim minute of the last news shown
  void whoIsNear(const Body*& body, const Child*& child) const;
  void demoChildren();
  void drawAgentCard(ScreenSize screen);
  std::string noticeText() const;
  void drawGuildPanel(ScreenSize screen);
  void drawMapOverlay(ScreenSize screen);
  const Settlement& hereabouts() const;
  void drawTownPlan(Rectangle map);
  void drawRoomPanel();
  bool mapPressed_ = false;  // the mouse button went down on the map
  bool townPlan_ = false;    // the map shows the plan of this town instead of the island
  bool cameraClose_ = false; // third-person camera pushed up against the player
  void drawPauseMenu(ScreenSize screen);
  void drawHelp(ScreenSize screen);
  void drawMarketPanel(ScreenSize screen);
  // town planning (planning_view.cpp)
  void openPlanning();
  void drawPlanningPanel(ScreenSize screen);
  bool orderRow(float x, float y, float cw, int guild, const std::string& structure, const std::string& name, std::string* msg, int* level);
  void startAtTownHall();
  int planTown_ = -1, planGuild_ = -1, planLevel_ = 0;
  std::string planMsg_;
  int buildingsSeen_ = 0;    // Planning::revision when the meshes were made
  // contracts and books (papers_view.cpp)
  int papersHere() const;
  std::string papersLine(int building) const;
  void openPapers(int building);
  // things to point at (items_view.cpp)
  void aimAtItem();
  void pointAtItem();
  void updateItems();
  void startAtTheft(bool again);
  void drawItemFrame();
  void drawItemCard(ScreenSize screen);
  void drawPackPanel(ScreenSize screen);
  WorldRenderer::ItemView item_;
  bool aimed_ = false;  // item_ is what the player points at
  int gap_ = -1;        // and this of Player::taken has its empty place there
  void drawPapersPanel(ScreenSize screen);
  int papersAt_ = -1, paperPage_ = 0;
  uint32_t paper_ = 0;       // the contract that is being read
  int paperTab_ = -1;        // a kind of contract, or -1: all of them
  int salesBook_ = 0, salesPage_ = 0;  // 1: that of the business there is open, 2: that of the guild
  std::vector<std::pair<uint32_t, bool>> paperList_;  // contracts to choose from; true: a line in the book
  int paperKinds_[Contracts::KIND_COUNT] = {};
  uint32_t paperSeen_ = 0;   // Contracts::version of the list, and one more
  void listPapers();
  void drawSalesBook(const Sales::Book& book, Rectangle s);
  void drawBoardPanel(ScreenSize screen);
  int stallNearPlayer(float within = 9.f) const;
  int marketStall_ = -1;
  int marketPage_ = 0;
  std::string marketMsg_;
  void drawIntro(ScreenSize screen);
  void drawToasts(ScreenSize screen);
  void drawDebug(ScreenSize screen);
  void applyCursor();
  void setModal(Modal m);
  void closeModal();
  void toast(const std::string& text, int level = 0);
  float dayFactor() const;
  std::string clockString() const;
  std::string seasonName() const;
  const Building* nearestGuildHall(float maxDist) const;
  void demoStep(float dt);
  // fighting (combat_view.cpp)
  void updateCombat(float dt);
  void poseFighters();  // tells the renderer how they hold themselves
  void drawCombat3D(bool playerVisible);
  void drawCombatHud(ScreenSize screen);
  void startAtOutlaw();
  // wild animals (wild_view.cpp)
  void drawWildlife();        // hands them to the renderer; before drawWorld
  // cats, dogs and mice (pet_view.cpp)
  enum class PetAct : uint8_t { Stroke, Adopt, Along, Home, Release, Leave };
  struct PetChoice { PetAct act; std::string text; };
  void drawTownAnimals();     // part of drawWildlife
  const wild::TownAnimal* petInFront() const;
  std::string petTitle(const Pet& p) const;
  bool startPet();
  std::vector<PetChoice> petChoices(const Pet& p) const;
  void petChoose(PetAct act);
  void updatePet();
  void drawPetPanel(ScreenSize screen);
  void startAtPet(const std::string& kind);
  uint32_t pet_ = 0;          // the one the panel is about
  std::vector<TalkLine> petLog_;
  // places.cpp
  void startAtPlace(const std::string& what, bool skipTime = true);  // skipTime: to an hour when there is most to see
  bool startAtTable(const std::string& trade, bool skipTime);
  void travelTo(Vec2 to);     // from the map, for looking around: at once to the nearest place there one can stand
  void arrive(float height);  // after the player was put somewhere else, on whatever is under this height
  void drawTravelList(Rectangle r);
  void startAtAnimal(const std::string& kind);
  // goblins, orcs, dwarves and beasts (myth_view.cpp)
  void drawFishing();         // boats, nets and weirs, likewise; after drawMyth
  void drawExpeditions();     // the camps of adventurers, and their ropes in the rock, likewise
  void drawGold();            // outcrops, the camps and carts of the gold diggers, and their ore (gold_view.cpp)
  const Furniture* vaultHere(const Building** hall) const;
  std::string vaultText() const;
  void drawGoldMarks(const Rectangle& map, float k);  // on the map of the island: what has been found
  struct Tow { Vec2 ox, cart; float yaw = 0, stride = 0; bool seen = false; };
  void drawHorses();          // those in the stables and yards, and before the carts (horse_view.cpp)
  void drawPloughs();         // and the oxen before them
  std::string horseText() const;
  std::unordered_map<uint32_t, Tow> led_;               // Beast::id -> the horse on the way, and its cart
  std::vector<std::pair<Vec2, uint32_t>> horsesHere_;   // drawn in this frame, by Beast::id
  std::unordered_map<uint32_t, Tow> tows_;  // Goldfields::Company::id -> its cart on the way
  void drawMyth();            // hands them and their camps to the renderer; after poseFighters, before drawWorld
  bool startParley();
  void updateParley();
  void drawParley(ScreenSize screen);
  bool drawBeingCard(ScreenSize screen);
  void drawCamps(Rectangle map, float scale);
  static constexpr bool kShowAllFolk = true;  // for testing: false hides those the player has not found yet
  bool onMap(const myth::Band& b) const;
  Vec2 whereIs(const myth::Band& b) const;    // their camp, or where one of those without a camp is now
  int campMarkAt(Vector2 mouse, Rectangle map, float scale) const;  // the band whose mark is there, or -1
  bool standBefore(Vec2 at, float away);                             // puts the player there, looking at it
  void visitCamp(int band);
  void startAtMyth(const std::string& race);
  myth::Realm realm_;
  myth::Parley parley_;
  std::unordered_map<size_t, float> strides_;  // of the unicorns
  wild::Wildlife wild_;
  wild::Birds birds_;
  wild::TownAnimals town_;
  wild::Herds herds_;
  combat::Skirmish combat_;
  combat::Dir fightDir_ = combat::DIR_right;
  Vector2 mousePush_{0, 0};
  float hurt_ = 0, parry_ = 0;  // fading flashes
  Vec2 lurkAt_;
  float lurkDist_ = -1;
  double lastLurkScan_ = -1;

  // sound (sound_view.cpp)
  void initSound();
  void closeSound();
  void updateSound(float dt);
  void drawVolume(Rectangle r);  // the slider in the pause menu
  std::string soundFile() const;
  std::future<std::shared_ptr<const audio::Bank>> soundBank_;  // being computed
  audio::Mixer mixer_;
  audio::Soundscape soundscape_;
  AudioStream soundOut_{};
  float volume_ = 80;  // percent
  bool volumeChanged_ = false;

  // state
  AppOptions opt_;
  Sim sim_;
  Crowd crowd_;  // the people around the player as they are seen, walking in real time
  SpriteAtlas atlas_;
  WorldRenderer renderer_;
  Scene scene_ = Scene::Editor;
  WorldParams params_;

  // editor state
  std::unique_ptr<GenJob> gen_;
  float shownProgress_ = 0;
  std::vector<uint8_t> previewRgb_;
  int previewSize_ = 0;
  bool previewValid_ = false;
  WorldStats stats_{};
  bool haveStats_ = false;
  double genMs_ = 0;
  float editorScroll_ = 0;
  std::string seedText_;
  double genStart_ = 0;

  // game state
  Camera3D camera_{};
  float playerY_ = 0;
  int lastCave_ = -1, shotFrames_ = 0;
  std::vector<double> spinTimes_;  // when each frame of --spin was done
  int speed_ = 1;
  float simAccum_ = 0;
  Modal modal_ = Modal::None;
  bool showIntro_ = false;
  float introT_ = 0;
  int guildJob_ = -1;
  std::string guildMsg_;
  int guildMsgLevel_ = 0;
  bool leaveArmed_ = false;  // "Leave guild" was clicked once and waits for the confirming click
  int boardJob_ = -1;
  std::string boardMsg_;
  int boardMsgLevel_ = 0;
  bool debug_ = false;
  bool cursorLocked_ = false;
  float fps_ = 0;
  std::vector<Toast> toasts_;
  std::vector<util::LogEntry> logView_;
  double lastLogPoll_ = 0;
  bool quit_ = false;
  float dt_ = 0.016f;

  // demo
  bool demo_ = false;
  std::string demoDir_;
  float demoClock_ = 0;
  float demoReal_ = 0;
  int demoStep_ = 0;
  bool demoShotProgress_ = false;
  bool demoStartedGen_ = false;
  std::string pendingShot_;
  float pendingShotT_ = 0.f;
  bool pendingShotGo_ = false;
  size_t lastBuildingCount_ = 0;
};
