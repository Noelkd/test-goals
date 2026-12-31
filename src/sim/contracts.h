#pragma once
// Agreements in writing. Every contract is a document: who agreed on what, who wrote and signed it, and where each copy of
// it lies: in the chest at home, on the shelves of the town hall, in a pocket, or as a line in a book.
//
// What there is to write is asked for by whoever needs it (Debts, a wedding, a new member of a guild) and becomes a Visit:
// by day those who have to sign walk to the writer, wait on the bench until one is free, sign, and carry their copy home.
// A kind of contract is an entry in assets/economy/contracts.xml and in Contracts::Kind. What signing it brings about is
// in Contracts::sign, and that is all a new kind needs.
// Everything runs on the main thread: minute() after the agents have moved, night() in Sim::finishDay.
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"

class Sim;
class Economy;
class Jobs;
struct Agent;

// One kind, as read from the file.
struct ContractKind {
  enum Place : uint8_t { TownHall = 0, Temple, GuildHall, Court };
  std::string id, name;
  int on = -1;                   // resource it is written on
  float sheet = 0.25f;
  int copies = 1;
  bool book = false, absent = false;
  uint8_t at = TownHall;
  std::vector<int> by, second;   // occupations; an empty `by`: the senior member on duty in the hall
  float fee = 0, freeBelow = 0;
  int minutes = 15, guests = 0;
  float notary = 0;              // what a notary asks to put a seal on it; 0: nobody has this kind notarized
};

struct ContractRules {
  std::vector<ContractKind> kinds;  // by Contracts::Kind
  float lose = 0.0004f, copyFee = 0.5f;
  int keep = 20, wait = 5;
  std::vector<int> notaries;        // occupations
  int sealing = 10;                 // minutes at the notary's desk
  float sealKeeps = 15;             // coins that have to be left to somebody who goes to a notary
  bool load(const std::string& assetsDir, const Economy& econ, const Jobs& jobs, std::string& err);
};

class Contracts {
 public:
  enum Kind : uint8_t { Loan = 0, Warrant, Marriage, Membership, Birth, Death, Lease, Title, Indenture, KIND_COUNT };
  // A copy, or the line in the book.
  struct Paper {
    enum Where : uint8_t { Kept = 0, Carried, Lost };
    uint8_t where = Kept;
    bool line = false;             // in the book of that building
    PersonId keeper = kNoPerson;   // whose it is, or who carries it; kNoPerson: the bank, the temple or the guild
    int building = -1;             // where it is kept, or belongs
  };
  struct Contract {
    uint32_t id = 0;
    uint8_t kind = Loan, purpose = 0;  // purpose: Debts::Purpose, or the DeathCause; of a title: 1 with the land, 0 for a tithe
    int town = 0, guild = -1;
    PersonId a = kNoPerson, b = kNoPerson;  // borrower, debtor, husband, new member, the child or the dead, the apprentice; and the wife, or the master
    float sum = 0;
    uint32_t about = 0;            // a warrant: the loan note it rests on; a lease or a title: the building; an indenture: the trade
    int made = 0, ended = -1;      // days; made < 0: from before the story begins
    int when = 0;                  // a birth or a death: the day it happened; before 0: in the days before the story. A lease: the day it runs out. An indenture: how many days it takes
    PersonId writer = kNoPerson, second = kNoPerson;
    PersonId told = kNoPerson;     // who came to have it registered
    PersonId notary = kNoPerson;   // whose seal is on it
    int sealed = -1;               // and since which day
    std::vector<PersonId> guests;
    std::vector<Paper> papers;
    bool over() const { return ended >= 0; }
    bool proven() const {          // one copy is enough
      for (auto& p : papers)
        if (p.where != Paper::Lost) return true;
      return false;
    }
  };
  // Something that is still to be written, or copied.
  struct Visit {
    enum Stage : uint8_t { Agreed = 0, Coming, Writing };
    uint8_t kind = Loan, purpose = 0, stage = Agreed;
    bool copy = false;             // about a paper there is already
    bool seal = false;             // likewise, to a notary
    uint32_t about = 0;            // the contract to be copied or sealed, the note a warrant rests on, or the building
    int when = 0;
    int town = 0, guild = -1;
    PersonId a = kNoPerson, b = kNoPerson;
    float sum = 0;
    int32_t asked = 0, notBefore = 0, began = 0, until = 0;  // minutes
    std::vector<PersonId> coming;  // the first `needed` have to be there; the rest are guests
    size_t needed = 0;
    int office = -1, writer = -1;  // a building; an agent, once it is their turn
    PersonId writerWas = kNoPerson;
  };
  struct Tally {
    int written[KIND_COUNT] = {}, dropped[KIND_COUNT] = {}, absent[KIND_COUNT] = {};
    double waited[KIND_COUNT] = {};  // days in all from asking to signing
    int copies = 0, lost = 0, unproven = 0, noSheet = 0, sealed = 0, seals = 0, noSeal = 0;  // seals: used up; noSeal: times the market had none; unproven: contracts whose last copy went; noSheet: visits that found nothing to write on
    double parchment = 0, vellum = 0, fees = 0;
  };

  ContractRules rules;
  std::vector<Visit> visits;
  Tally tally;

  void found(Sim& sim);            // marriages and guild books from before the story begins
  void minute(Sim& sim);
  double takeSeal(Sim& sim, int town);  // one from the market, for a paper or a letter; returns the price for whoever uses it to pay, or -1 when there is none
  void settle(Sim& sim);           // at midnight: whoever is out goes home, to try again tomorrow
  void night(Sim& sim);            // what the day has changed: weddings, new members, the dead, papers that moved house or got lost

  // Asks for a document. The parties come and sign on one of the next days.
  void askLoan(Sim& sim, const Agent& a, uint8_t purpose, float sum);
  void askWarrant(Sim& sim, PersonId debtor, int town, uint32_t note, float sum);
  void askLease(Sim& sim, PersonId tenant, int town, int building, float rent, int until);
  void askIndenture(Sim& sim, PersonId youth, PersonId master, int town, int occ, int days, float fee);
  void askTitle(Sim& sim, PersonId holder, int town, int building, bool freehold);
  uint32_t foundLease(Sim& sim, PersonId tenant, int town, int building, float rent, int until);  // from before the story begins
  void passOn(uint32_t id, PersonId to);  // somebody else of the household is named in it now
  bool asked(uint8_t kind, PersonId a, int32_t* since = nullptr) const;
  double promised(int town) const;  // loans agreed and not yet signed
  // Writes it at once: takes the sheet, and pays the fee to the writer (an agent, or -1: the town). 0 if there is nothing to write on.
  uint32_t write(Sim& sim, Contract c, int writer, double fee, bool haveSheet = false);
  void end(uint32_t id, int day);
  void enrol(Sim& sim, PersonId who, int guild, int town);  // a line in the guild's book, there and then

  const Contract* find(uint32_t id) const;
  const Contract* of(uint8_t kind, PersonId who) const;     // the one in force; a marriage by either of the two
  const std::map<uint32_t, Contract>& all() const { return all_; }
  // A loose copy that lies in a building, for whoever shows it. Those in a pocket, and lost ones, are left out.
  struct Lying {
    uint32_t key = 0;              // of this copy alone, for good
    uint32_t contract = 0;
    PersonId owner = kNoPerson;    // whose copy it is; kNoPerson: a record of the office
    bool record() const { return owner == kNoPerson; }
  };
  const std::vector<Lying>& lyingIn(int building) const;    // cheap: looked up anew only when something has changed
  const std::vector<uint32_t>& linesIn(int building) const;  // the entries in force in the book kept there, oldest first
  int bookLines(int building) const { return (int)linesIn(building).size(); }  // 0: no book
  uint32_t version() const { return index(), version_; }    // another one when anything above has changed
  bool lose(uint32_t key);                                  // a copy that lay somewhere is gone; false if it was not there
  bool recover(uint32_t key);                               // it is back where it was; false if there is a new one by now
  bool proven(uint32_t id) const { const Contract* c = find(id); return c && !c->over() && c->proven(); }
  void carry(uint32_t id, PersonId by);     // a warrant in the hands of a collector
  void putBack(uint32_t id);

  // How a town keeps up with a kind of paper: the average wait lately, and that of the oldest one, in days. The sign by
  // which a trade will know that it needs more hands.
  float waitDays(int town, uint8_t kind) const;
  float oldest(int town, uint8_t kind, int32_t minute) const;

  bool free(const Sim& sim, const Agent& a) const;     // can leave what they are doing, and set off now
  const Visit* visitOf(PersonId who) const;            // one that they are out for, or sitting in as the writer
  std::string visitText(const Sim& sim, const Agent& a) const;  // "going to the town hall to sign for a loan"
  std::string title(const Sim& sim, const Contract& c) const;   // "Loan note of Tom Reed"
  std::string text(const Sim& sim, const Contract& c) const;    // what is written there
  std::string whereText(const Sim& sim, const Contract& c) const;  // where the copies are
  std::string papersText(PersonId who) const;          // "Papers: loan note, marriage lines"; empty without any

 private:
  void summon(Sim& sim);
  void send(Sim& sim, Visit& v, Agent& a);
  void release(Sim& sim, Visit& v);
  bool sign(Sim& sim, Visit& v);                       // false if nothing came of it
  bool canWrite(const Sim& sim, const Visit& v, const Agent& a) const;
  int freeWriter(const Sim& sim, const Visit& v) const;
  int anyWriter(const Sim& sim, const Visit& v) const;  // in the town, wherever they are
  int secondFor(const Sim& sim, const ContractKind& k, int town, int office, int writer) const;
  int homeOf(const Sim& sim, uint8_t kind, int town, int guild) const;  // the building where it is written and the book is
  bool takeSheet(Sim& sim, int town, uint8_t kind, int writer);
  void payFee(Sim& sim, int writer, int town, double fee);
  void copyOut(Sim& sim, Visit& v);
  void sealIt(Sim& sim, Visit& v);
  static bool sealToBeHad(const Sim& sim, int town);
  void register_(Sim& sim, uint8_t kind, PersonId who, int when);  // a birth or a death of last night
  void toNotary(Sim& sim);                             // those who have a new paper and the coin for a seal
  bool pointless(const Sim& sim, const Visit& v) const;
  static Contract drawnUp(const Visit& v);  // what is written there
  int landlords(const Sim& sim, int town) const;  // where the house that lets the homes of a town keeps its papers
  Contract* mine(uint32_t id);  // to change it, which spoils the index
  void index() const;
  mutable std::vector<std::vector<Lying>> lying_;       // per building
  mutable std::vector<std::vector<uint32_t>> lines_;    // likewise
  mutable uint32_t version_ = 0;
  std::vector<uint32_t> fresh_;                         // written since the last look, for toNotary
  mutable bool stale_ = true;
  std::map<uint32_t, Contract> all_;
  std::unordered_map<PersonId, uint32_t> by_[KIND_COUNT];
  std::vector<uint32_t> carried_;                       // contracts with a copy on its way home
  std::vector<int> desks_;                              // agents at work who write something, as of the last look
  std::vector<float> wait_;                             // town * KIND_COUNT
  uint32_t next_ = 1;
};
