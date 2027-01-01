#pragma once
// Low-poly 3D people, modelled, dressed and animated in code (no model files).
//
// Model space: x forward, y up, z to the figure's right, feet at y = 0, about 1.78 m tall.
// A figure is a mesh skinned to 15 bones. Each frame somebody chooses a Pose (poseFor for everyday life, or
// joint angles set by hand, e.g. for a sword swing), and FigureRenderer draws it. Tools hang on the hand bones.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/lighting.h"
#include "raylib.h"

// How a villager of one occupation is dressed and what they carry.
struct NpcLook {
  std::string id;      // occupation id
  std::string guild;   // job id of the guild
  Color cloth{140, 140, 140, 255};  // the guild's colour
  std::string tool;    // resource id of the tool of the trade, empty = none
  bool outdoors = false;
};

enum FigureBone {
  FB_pelvis = 0, FB_chest, FB_head,
  FB_armR, FB_foreR, FB_handR, FB_armL, FB_foreL, FB_handL,
  FB_thighR, FB_shinR, FB_footR, FB_thighL, FB_shinL, FB_footL,
  FB_COUNT
};

// Angles in radians. `swing` moves a hanging limb forward (a knee bends with a negative swing) and leans the
// pelvis, chest and head forward; `side` lifts a limb away from the body, or tilts the trunk to the right;
// `twist` turns about the bone, positive towards the figure's right.
struct FigureJoint {
  float swing = 0, side = 0, twist = 0;
};

struct FigurePose {
  FigureJoint j[FB_COUNT];
  bool grounded = true;  // the lower foot is put on the ground; otherwise `lift` raises the hips
  float lift = 0;

  void blendTo(const FigurePose& to, float k);  // k = 0 keeps this pose, 1 takes the other
};

enum class FigureAct : uint8_t {
  Stand, Walk, Talk, Scold, Eat, Pray, Lie,
  Hammer,  // strike with the right hand
  Chop,    // two-handed: hoe, net, pole
  Stir,    // both hands round a pot or a frame
  Fine,    // small work held up before the eyes
  Drill,   // sword practice
  Reap,    // bent low, cutting in short sweeps: sickle
  Mow,     // upright, both hands swinging a long blade: scythe
  Thresh,  // beat what lies on the floor: flail
  Rake,    // draw something in along the ground
  Sow,     // cast seed from a basket on the arm
  Row,     // sit and pull at an oar
  Haul,    // draw something in hand over hand: a line, a net
  Strum,   // a lute before the chest
  Pipe,    // both hands on a pipe at the lips
  Drum,    // two sticks on a drum at the belt
  Juggle,  // the balls are props: see jugglerBall
  Tell,    // a story, with both arms
  Clap,
  Beg,     // on the knees, a hand held out
  Reach,   // hold something up high, to a lantern
  Milk,    // on a low stool, both hands at the udder in turn
  Drink,   // a mug in the right hand, lifted to the lips every now and then
  Call,    // an arm up, to be served
  Climb,   // up or down a rock face with a hook in either hand; `stride` moves the limbs
  Dig,     // drive a spade in, and throw the earth aside
  Shoot,   // draw a bow, aim and let go
};

struct FigureMotion {
  FigureAct act = FigureAct::Stand;
  float time = 0;    // seconds, offset per person so that nobody moves in step
  float stride = 0;  // walk cycle, radians; grows with the distance covered
  float speed = 0;   // metres per second
  float drunk = 0;   // 0..1: how unsteady they are
  uint8_t legs = 0;  // whatever the arms do: 1 sits on the ground, 2 kneels
  int carry = 0;     // 0 empty hands, 1 upright pole in the right hand, 2 load hanging from the right hand, 3 load held before the chest, 4 a tray on the right palm
};

// Where ball k of three is (model space) for FigureAct::Juggle at the same time.
Vector3 jugglerBall(float time, int k);
FigurePose poseFor(const FigureMotion& m);
// A fighter's upper body: the right hand is brought to a point (model space), the left arm kept up in guard.
// turn: how far the shoulders go round with the blow, positive to the right. Call it after everything else is posed.
void poseSwordArm(FigurePose& p, Vector3 hand, float turn, bool standing);
float strideAdvance(float metres, float speed);  // walk cycle covered by a distance
// Bone matrices for a pose, from the rest pose to model space.
void figureBones(const FigurePose& p, Matrix out[FB_COUNT]);

class FigureRenderer {
 public:
  struct Person {
    int look = -1;           // index into the looks given to setLooks; -1 = the player
    uint32_t seed = 0;       // picks body, face, hair and colours
    uint32_t livery = 0;     // 0xRRGGBB: clothes in the colours of a noble house, 0 = those of the trade
    bool unarmoured = false; // a soldier whose armour is worn out: a plain coat and a cap
    float shabby = 0;        // 0 new clothes .. 1 in rags: the colours have gone
    Vector3 pos{};           // where the feet stand (for Lie: where the head rests)
    float yaw = 0;
    float lean = 0;          // the whole figure tips forward by this angle, to lie along a rock face
    bool pack = false;       // a backpack, with a camp roll on top
    FigurePose pose;
    bool lying = false;
    bool sprawled = false;   // lying in the open: the whole body shows, not just the head above the covers
    bool toolInHand = true;
    int tool = -1;           // from toolIndex(): instead of the tool of the trade
    bool lantern = false;    // carries a lantern instead of the tool of the trade
    bool visible = true;     // false: only its shadow is needed
    bool indoors = false;
    float distance = 0;      // from the camera, picks the level of detail
    // what runs in the family, and the years
    bool woman = false;
    float age = 30;
    float skin = 1;          // 0 fair .. 4 dark
    float build = 1;         // height relative to others of their sex
    int hair = 2;            // 0 black, dark brown, brown, auburn, light brown, 5 blond
  };

  bool init(std::string* err);
  void unload();
  void setLooks(const std::vector<NpcLook>& looks);
  int lookCount() const { return (int)outfits_.size() - 1; }
  FigureAct workAct(int look) const { return outfit(look).work; }
  int carry(int look) const { return outfit(look).carry; }
  static int toolIndex(const std::string& name);         // -1 unknown
  void setWares(const std::vector<std::string>& ids);    // by Economy resource: what may be carried about
  static int wareIndex(int res, bool armful);            // the tool that is this ware before the chest (FigureMotion::carry 3)
  static FigureAct toolUse(const std::string& name);     // how somebody works with it

  void begin(const Vector3& cam) { cam_ = cam; people_.clear(), plain_.clear(); }
  Vector3 add(const Person& p);  // returns where the grip of the right hand is
  void addProp(int tool, Vector3 pos, const Person& near);  // something that nobody holds: a ball in the air, a hat on the ground
  // beyond kPlain addPlain() will do, and beyond kSimple faces and folds do not matter
#ifdef TEST_GOALS_MOBILE
  static constexpr float kPlain = 45.f, kSimple = 14.f;
#else
  static constexpr float kPlain = 150.f, kSimple = 60.f;
#endif
  void addPlain(const Person& p, float stride);  // somebody far away, all drawn in one go; stride: of the walk, 0 when standing
  void drawShadow(const SceneLight& s, int cascade);
  void draw(const SceneLight& s);
  int drawn() const { return (int)(people_.size() + plain_.size()); }

 private:
  struct Outfit {
    NpcLook look;
    int body = 0;       // 0 tunic, 1 robe, 2 armour
    int hat = 0;
    bool apron = false, cape = false, sword = false, pauldrons = false, boots = false;
    Vector3 cloth, legs, hatCol, accent, trim;
    FigureAct work = FigureAct::Hammer;
    int carry = 0;
    int tool = -1;
  };
  struct Queued {
    Matrix bones[FB_COUNT];
    Vector3 pal[8];
    const Mesh* body = nullptr;
    const Mesh* tool = nullptr;
    const Mesh* pack = nullptr;
    bool visible = true, indoors = false;
    float distance = 0;
  };
  const Outfit& outfit(int look) const { return outfits_[(size_t)(look + 1 < (int)outfits_.size() ? look + 1 : 0)]; }
  struct Dress { Vector3 pal[8]; bool woman = false; int hair = 0, face = 0; float scale = 1; };
  Dress dress(const Person& p) const;
  struct Plain { float x, y, z, scale, c, s, stride, gown; Color cloth, legs, skin, top; };
  const Mesh* bodyFor(const Outfit& o, bool woman, int hair, int face, bool far);
  void drawList(LitShader& sh, int cascade = -1);  // cascade >= 0: into that shadow map

  std::vector<Outfit> outfits_;  // [0] is the player
  std::vector<Outfit> plainCoats_;  // by look: the same people without their armour
  Outfit child_;                 // of children; the colour of the cloth is that of a parent's trade
  static constexpr float kGrownUp = 14;
  const Outfit& worn(const Person& p) const { return p.look >= 0 && p.age < kGrownUp ? child_ : p.unarmoured && p.look < (int)plainCoats_.size() ? plainCoats_[(size_t)p.look] : outfit(p.look); }
  std::vector<Queued> people_;
  std::vector<Plain> plain_;
  Mesh plainMesh_{};
  unsigned int plainVbo_ = 0;
  int plainRoom_ = 0;
  LitShader plainShader_;
  std::unordered_map<uint32_t, Mesh> bodies_;
  std::vector<Mesh> tools_;
  int lanternTool_ = -1, packTool_ = -1;
  Texture2D tex_{};
  Material mat_{};
  LitShader lit_, depth_;
  int bonesLoc_[2] = {-1, -1}, palLoc_ = -1, insideLoc_ = -1;
  Vector3 inside_{};
  Vector3 cam_{};
};
