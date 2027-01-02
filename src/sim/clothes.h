#pragma once
// What becomes of worn-out clothes.
//
// Everybody wears out what they own (Sim::wearOut) and buys another (Sim::doShop). Who can pay for new clothes gives the
// old ones to a dealer in old clothes, for a few coins; who cannot buys second-hand ones (ResourceDef::second). People
// with coin to spare do not wait until the coat is in rags, so theirs can often be mended; what was somebody else's
// before never can. The dealers are the occupations with old-clothes="true", fripperers and botchers. They make
// second-hand clothes of what can be mended (cast_offs) and sell the rest as rags, to the paper mill and to others.
//
// Only linen makes rags that paper can be made of, so ResourceDef::rags says how much of each thing is linen.
//
// Of other things that are worn out something is left as well (ResourceDef::scrap): the iron of a tool, the copper of a
// pot, the leather of a shoe, the wool of a coat. It goes the same way, in the same bundle and to the same dealers, who
// sell it to smiths, founders, cobblers and quilters. Old furniture and chests go on the fire at home.
#include <cstddef>
#include <cstdint>

class Sim;
struct Agent;

// First guesses, all of them.
struct ClothesRules {
  float mends = 0.4f;        // chance that something worn to the end can still be mended; it rises to 1 for who changes clothes early
  float dealerPays = 0.6f;        // of the price in the market, what a dealer pays for old clothes and rags
  float keepDays = 6.f;       // of mending that a dealer keeps waiting; the rest is torn up for rags
  float ragStore = 25.f;      // rags that a dealer keeps at most
  float scrapStore = 10.f;    // and of each kind of scrap
  int waits = 2;              // days that somebody keeps a bundle for the dealer, before it goes to the market
};

class Clothes {
 public:
  struct Tally {
    int bundles = 0;                   // that people sold
    double mendable = 0, rags = 0, scrap = 0;  // handed on by people
    double paid = 0;                   // coins they were given
    double torn = 0, thrown = 0;       // clothes a dealer tore up for want of buyers; rags nobody wanted
  };

  ClothesRules rules;
  Tally tally;

  // How much faster than need be somebody goes through their things, 1 for who has to save.
  static float ease(float coin);
  // They have another one of Economy::wants()[want], and the old one goes into their bundle. Touches nobody else.
  void renew(const Sim& sim, Agent& a, size_t want, bool second) const;
  // One of these is worn out: what is left of it goes into their bundle, or on their fire. Touches nobody else.
  void leave(const Sim& sim, Agent& a, int res) const;
  // How worn their clothes look, 0 new .. 1 in rags.
  float worn(const Sim& sim, const Agent& a) const;
  bool inRags(const Sim& sim, const Agent& a) const { return worn(sim, a) >= 1.f; }

  void minute(Sim& sim);  // dealers buy what people have for them
  void night(Sim& sim);
};
