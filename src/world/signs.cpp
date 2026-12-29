#include "world/signs.h"

#include "world/world.h"

namespace signs {

static const char* kGuildIds[kGuilds] = {
    "government", "army", "police", "fire", "farm", "blacksmith", "carpenter", "wizard", "necromancer", "explorer", "adventurer",
    "bakers", "brewers", "butchers", "fishmongers", "grocers", "innkeepers", "weavers", "tailors", "tanners", "cordwainers", "goldsmiths",
    "founders", "armourers", "masons", "chandlers", "merchants", "carters", "watermen", "physicians", "clergy", "scriveners", "lawyers",
    "musicians", "servants", "nobility", "assassins", "bandits", "brothels", "pirates", "smugglers", "swindlers", "thieves"};
static const char* kMannerNames[kManners] = {"Golden", "Black", "White", "Merry", "Crooked", "Old", "Laughing", "Red", "Silver", "Sleeping", "Drunken", "Blue"};
static const char* kChargeNames[kCharges] = {"Lamb", "Boar", "Hart", "Anchor", "Plough", "Goose", "Friar", "Bell", "Bear", "Barrel", "Wheatsheaf", "Heron"};

const char* guild(int sign) { return sign >= 0 && sign < kGuilds ? kGuildIds[sign] : ""; }

std::string tavernName(int manner, int charge) { return std::string("The ") + kMannerNames[manner] + " " + kChargeNames[charge]; }

int forGuild(const std::string& jobId) {
  for (int i = 0; i < kGuilds; ++i)
    if (jobId == kGuildIds[i]) return i;
  return kPlain;
}

int forTavern(const std::string& name) {
  for (int m = 0; m < kManners; ++m)
    for (int c = 0; c < kCharges; ++c)
      if (name == tavernName(m, c)) return kFirstTavern + m * kCharges + c;
  return -1;
}

int forBuilding(const Building& b, const std::string& jobId) {
  if (b.yard) return -1;    // no door to hang one over
  if (b.livery) return -1;  // a manor flies the colours of its house
  if (b.kind == BK_workplace || b.kind == BK_guildhall) return forGuild(jobId);
  if (b.kind != BK_public || b.structureId != "tavern") return -1;
  const int t = forTavern(b.name);
  return t >= 0 ? t : forGuild("brewers");
}

}  // namespace signs
