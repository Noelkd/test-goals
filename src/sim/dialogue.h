#pragma once
// What villagers say, loaded from assets/dialogue/*.xml, and the state of one conversation.
// The conversation itself is run by Sim (startTalk / talkChoose / endTalk in dialogue.cpp).
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

class Jobs;

// Facts about the speaker and the moment that a line can ask for, e.g. "need:hunger", "port", "friend".
using TalkTags = std::set<std::string>;
using TalkVars = std::map<std::string, std::string>;

struct DialogueLine {
  std::string text;
  std::vector<std::pair<std::string, bool>> when;  // (tag, wanted); all must hold
  std::vector<std::string> jobs;                   // guild ids, any of them; empty = everybody
  int priority = 0;                                // only the highest priority among the lines that fit is used
};

class Dialogue {
 public:
  // Reads every file in assets/dialogue. Unknown sections, tags and {placeholders} are errors, and so is a
  // section without a line that fits everybody. Guilds that do not exist are only warned about, so that one can
  // be taken out of the game without editing the dialogue.
  bool load(const std::string& assetsDir, const Jobs& jobs, std::string& err, std::vector<std::string>* warnings = nullptr);
  const std::vector<DialogueLine>& section(const std::string& id) const;
  const std::map<std::string, std::vector<DialogueLine>>& sections() const { return sections_; }
  // A line of the section that fits; the same seed gives the same line. Lines in `used` are avoided while
  // there are others, and the chosen one is added to it.
  std::string pick(const std::string& section, const TalkTags& tags, const std::string& job, uint64_t seed,
                   std::set<std::string>* used = nullptr) const;
  static std::string fill(const std::string& text, const TalkVars& vars);

 private:
  std::map<std::string, std::vector<DialogueLine>> sections_;
};

// A small favour for a villager. The reward is taken from the giver's purse when it is agreed.
struct Errand {
  enum Kind : uint8_t { None = 0, Ware, Meal, Message };
  uint8_t kind = None;
  uint32_t giver = 0, target = 0;  // agent ids; target: who the message is for
  int res = -1;                    // the ware to bring
  float reward = 0;
  int32_t due = 0;                 // sim minute after which nobody waits for it any more
};

// What the player and one villager are to each other.
struct Acquaintance {
  int talks = 0, favours = 0;
  int32_t lastTalkDay = -1, lastErrandDay = -1;
};

enum class TalkAct : uint8_t {
  Work, Needs, Family, Town, Rumour, Trade, Buy, Sell, Fence, AskErrand, Accept, Decline, Deliver, Abandon, Back, Farewell,
  Ruler, Petition, AskTax, AskAlms, AskWatch, AskFeast, AskNobility, Gift,  // the lord of the town, and speaking to one
  Propose, Supper,  // come after Family: marriage, and eating with one's wife
  Prayers           // a priest is paid to pray with somebody who bears the player a grudge
};
struct TalkOption {
  TalkAct act = TalkAct::Farewell;
  std::string text;
  int res = -1;         // Buy, Sell
  bool enabled = true;
  int taken = -1;       // Fence: index into Player::taken
};

struct Conversation {
  enum class Page : uint8_t { Topics, Trade, Offer, Petition };
  struct Said {
    bool player = false;
    std::string text;
  };
  bool open = false;
  uint32_t agent = 0;
  bool indoors = false;
  Page page = Page::Topics;
  std::vector<Said> log;
  std::vector<TalkOption> options;
  Errand offer;                 // on the table while page == Offer
  std::set<std::string> used;   // lines already spoken
  int turn = 0, rumours = 0;
  bool askedFamily = false;
};
