#pragma once
// Books of sales. Every shop, tavern, stall and farm writes down what it sells, day by day: how much of what, for how much
// and to whom. A guild adds up in its hall what its members have sold. The adventurers' shop is a business like the others.
//
// Whatever sells something calls Sales::sold, on the main thread. The same thing sold to the same customer on one day is
// one line, whoever of the shop has made it. A book is kept in the building the goods come from, for `keep` days. Thieves and the like write nothing down.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"

class Sim;
struct Agent;

struct SalesRules {
  int keep = 14;                   // days a line stays in the book
  float lines = 400;               // that go on a sheet, of paper or else of parchment
  float margin = 1.25f;            // as many sheets' worth when they write small and between the lines. Then no more goes on it
  bool load(const std::string& assetsDir, std::string& err);
};

class Sales {
 public:
  enum To : uint8_t { Someone = 0, Stalls, Guests, Households, Townsfolk, OtherTowns };
  struct Line {
    int32_t day = 0;
    int16_t res = -1;
    uint8_t to = Someone;
    PersonId buyer = kNoPerson, seller = kNoPerson;  // buyer: with Someone
    int times = 0;
    float qty = 0, coin = 0;
  };
  struct Book {
    int building = -1, guild = -1;  // guild >= 0: that of the guild whose hall it is
    std::vector<Line> lines;        // oldest day first
    float written = 0;              // on the sheet that is begun, in lines
    double total = 0;               // coins, ever
    PersonId last = kNoPerson;      // who sold something last, and has to see to the next sheet
  };
  struct Tally {
    long sales = 0, lines = 0;
    double coin = 0, sheets = 0;
    int noSheet = 0;
    long unwritten = 0;             // lines for which there was no room left
  };

  SalesRules rules;
  Tally tally;

  void found();
  // `building` -1: where the seller keeps their goods. seller -1: a stall of the market.
  void sold(Sim& sim, int seller, int building, int res, float qty, double coin, uint8_t to, PersonId buyer = kNoPerson);
  void sold(Sim& sim, const Agent& seller, int res, float qty, double coin, uint8_t to, PersonId buyer = kNoPerson);
  void retail(Sim& sim, const std::vector<float>& qty);  // at midnight: what the stalls have sold today, by town * resource
  static int stallFor(const Sim& sim, int town, int res);  // a stall that has it, or -1
  void night(Sim& sim);            // old lines go, new sheets are bought

  const Book* of(int building) const;       // that of the business there; null without any line
  const Book* ofGuild(int building) const;  // that of the guild whose hall it is
  int booksIn(int building) const { return (of(building) != nullptr) + (ofGuild(building) != nullptr); }
  std::string title(const Sim& sim, const Book& b) const;             // "Sales of the bakehouse"
  std::string text(const Sim& sim, const Book& b, const Line& l) const;  // "3 bread to Tom Reed, 4.5 coins"
  size_t linesKept() const;
  static std::string placeName(const std::string& building);  // "the bakehouse", "the Laughing Goose"
  static float takings(const Book& b, int day);

 private:
  void add(Book& b, const Line& l, bool names);
  std::unordered_map<int, Book> shops_, guilds_;  // by building
};
