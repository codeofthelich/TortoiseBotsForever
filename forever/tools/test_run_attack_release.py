#!/usr/bin/env python3
"""Compile the real host attack dispatch/release and leader parking block against
small strategy/core doubles. Reproduce death -> out-of-combat park -> distant
next Keeper; this tests the host seam, not navigation or a running worldserver.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

def block(text, start):
    start = text.index('{', text.index(start))
    depth = 0
    for end in range(start, len(text)):
        depth += (text[end] == '{') - (text[end] == '}')
        if not depth:
            return text[start:end + 1]
    raise AssertionError('unclosed block')

class AttackRelease(unittest.TestCase):
    def test_between_keepers(self):
        orders = (ROOT / 'forever/src/host/TbOrders.cpp').read_text()
        player = (ROOT / 'ai/playerbot/PlayerbotAI.cpp').read_text()
        movement = (ROOT / 'ai/playerbot/strategy/actions/MovementActions.cpp').read_text()
        pure = (ROOT / 'forever/src/host/TbOrderQueuePure.h').read_text()
        dispatch = block(orders, 'if (o.verb == "attack" || o.verb == "assist")')
        attack_target = ('bool RunAttackTarget(Player* bot, PlayerbotAI* ai, Player* owner, ObjectGuid unit, bool fromRun, bool autonomous = false) '
                         + block(orders, 'bool RunAttackTarget('))
        # The Run wrapper clears an ordinary order's hold before the verb runs (RunVerb).
        ownership = orders[orders.index('bool const holdOrder ='):orders.index('std::string const result = RunVerb(', orders.index('bool const holdOrder ='))]
        release = block(player, 'void PlayerbotAI::EndStayForOrder()')
        active = block(player, 'bool PlayerbotAI::HasActiveMovementStrategy()')
        park = 'if (RunLeads().count(bot->GetGUID())) ' + block(orders, 'if (RunLeads().count(guid))')
        useful = block(movement, 'bool MovementAction::isUseful()')
        should_hold = block(pure, 'inline bool ShouldHoldLead(')
        code = r'''
#include <string>
#include <set>
#include <map>
#include <sstream>
#include <iostream>
using ObjectGuid = int;
namespace BotState { enum State { BOT_STATE_COMBAT, BOT_STATE_NON_COMBAT, BOT_STATE_REACTION }; }
using namespace BotState;
struct Unit { bool IsAlive() { return true; } int GetGUID() { return 2; } };
struct Player {
 bool combat=false; Unit target; bool group=true; int guid=1;
 bool IsInCombat() { return combat; } int GetGUID(){return guid;}
 int GetMapId(){return 70;} float GetPositionX(){return 105.8f;}
 float GetPositionY(){return 271.1f;} float GetPositionZ(){return -26.5f;}
 void* GetGroup(){return group ? this : nullptr;}
 Unit* GetVictim(){return &target;} int GetTarget(){return 2;}
 bool IsValidAttackTarget(Unit*){return true;}
};
Player* assistPlayer=nullptr;
namespace ObjectAccessor { Player* FindPlayer(int){return assistPlayer;} Unit* GetUnit(Player&,int){return nullptr;} }
int ignoreNotes=0;
struct PlayerbotAI {
 std::set<std::string> modes[3]; bool runHold=false, dropped=false; int selected=0; int strategyEdits=0;
 bool HasStrategy(std::string const& s, int state){return modes[state].count(s);}
 void ChangeStrategy(std::string const& names, int state) {
  ++strategyEdits;
  std::istringstream input(names); std::string word;
  while(std::getline(input,word,',')) {if(word[0]=='+') modes[state].insert(word.substr(1)); else modes[state].erase(word.substr(1));}
  // Production ChangeStrategy revokes movement ownership on movement changes.
  if(names.find("stay")!=std::string::npos || names.find("follow")!=std::string::npos) runHold=false;
 }
 void SetMovementStrategy(std::string const& mode) {
  for(int i=0;i<3;++i) {modes[i].erase("stay");modes[i].erase("follow"); if(mode=="stay" || i!=BOT_STATE_COMBAT) modes[i].insert(mode);}
  runHold=false;
 }
 void SetRunHoldActive(bool v){runHold=v;}
 bool HasActiveMovementStrategy();
 std::string GetDefaultMovementStrategy(){return "follow";}
 int GetState(){return BOT_STATE_COMBAT;}
 void DropQueuedMovementOrders(){dropped=true;}
 void EndStayForOrder();
};
namespace ai { constexpr char const* kMovementModeStrategies[]={"stay","follow","guard","free","passive","wander"}; struct PullStrategy { static PullStrategy* Get(PlayerbotAI*){return nullptr;} bool HasPullStarted(){return false;} bool IsCommandActive(){return false;} }; }
namespace TortoiseBots { namespace i13 { void NoteExplicitTarget(Player*,int){++ignoreNotes;} } }
std::set<int> leads{1};
auto& RunLeads(){return leads;}
std::map<int,int> holds;
auto& RunHolds(){return holds;}
void WriteStay(PlayerbotAI*,float,float,float,int){}
void RememberLeadStand(Player*){holds[1]=1;}
void MarkRunAttackTarget(PlayerbotAI*,bool,int){}
bool AttackThroughMark(Player*,PlayerbotAI* ai,Player*,int unit,char const*) {ai->selected=unit; return true;}
ATTACK_TARGET
struct Order {std::string verb="attack"; bool fromRun=true; int unit=2,who=0;};
bool ShouldHoldLead(bool following,bool inCombat,bool pullActive) SHOULD_HOLD
void Park(Player* bot, PlayerbotAI* ai) { PARK }
bool PlayerbotAI::HasActiveMovementStrategy() ACTIVE
void PlayerbotAI::EndStayForOrder() RELEASE
bool CanReach(PlayerbotAI* ai) USEFUL
std::string Dispatch(Player* bot,PlayerbotAI* ai,Player* owner,Order const& o) {
 bool const sightOwned = false; // the doubles carry no sight hold
 OWNERSHIP
 DISPATCH
}
int failures=0;
#define CHECK(x) do {if(!(x)){++failures;std::cerr<<"FAIL "<<#x<<"\n";}}while(0)
int main(){
 Player tank; assistPlayer=&tank; PlayerbotAI brain; Order order;
 // Keeper 1 dies; default follow returns, then the real run-leader hook parks.
 brain.selected=1; tank.combat=false; brain.SetMovementStrategy("follow");
 Park(&tank,&brain);
 CHECK(brain.runHold); CHECK(!CanReach(&brain));
 // Next Keeper is awake 9.1 yd away. Combat flag can still be false when its
 // attack order arrives, exactly the window where restoring follow re-parks.
 CHECK(Dispatch(&tank,&brain,&tank,order)=="ok");
 CHECK(brain.selected==2); CHECK(brain.dropped);
 for(int i=0;i<3;++i) CHECK(!brain.HasStrategy("stay",i));
 CHECK(CanReach(&brain)); CHECK(!brain.runHold); CHECK(holds.empty());
 Park(&tank,&brain); CHECK(CanReach(&brain)); CHECK(!brain.runHold);
 // Repeat across the remaining wave deaths, not just the first release.
 for(int wave=3;wave<=4;++wave){
  brain.SetMovementStrategy("follow"); Park(&tank,&brain);
  CHECK(!CanReach(&brain)); order.unit=wave;
  CHECK(Dispatch(&tank,&brain,&tank,order)=="ok");
  Park(&tank,&brain); CHECK(CanReach(&brain)); CHECK(brain.selected==wave);
 }
 // Run-owned party attacks/assists release a non-leader's stay but preserve
 // follow, so DPS can regroup without waiting for a later come order.
 Player member; member.guid=3; PlayerbotAI memberBrain;
 for(auto const* verb : {"attack", "assist"}) {
  order.verb=verb; order.fromRun=true;
  memberBrain.SetMovementStrategy("stay");
  CHECK(Dispatch(&member,&memberBrain,&tank,order)=="ok");
  CHECK(CanReach(&memberBrain)); CHECK(memberBrain.dropped);
  CHECK(memberBrain.HasStrategy("follow",BOT_STATE_NON_COMBAT));
  CHECK(memberBrain.HasStrategy("follow",BOT_STATE_REACTION));
  Park(&member,&memberBrain);
  CHECK(!memberBrain.runHold); CHECK(CanReach(&memberBrain));
  CHECK(memberBrain.HasStrategy("follow",BOT_STATE_NON_COMBAT));
 }
 order.verb="attack";
 // A non-run explicit attack still releases stay and retains default follow.
 order.fromRun=false; brain.SetMovementStrategy("stay");
 CHECK(Dispatch(&tank,&brain,&tank,order)=="ok"); CHECK(CanReach(&brain));
 CHECK(brain.HasStrategy("follow",BOT_STATE_NON_COMBAT));
 // Rejected no-party command does not clear a player's stay.
 tank.group=false; brain.SetMovementStrategy("stay");
 CHECK(Dispatch(&tank,&brain,&tank,order)=="fail:no-party"); CHECK(!CanReach(&brain));
 // Autonomous out-of-fight lead defence (the lift's own engagement) must not drop a same-tick player stay/flee order
 // or remove the commander's ignore entry, and must not rewrite the bot's movement modes (its saved epoch).
 Player lead; PlayerbotAI leadBrain; leadBrain.SetMovementStrategy("stay");
 int editsBefore = leadBrain.strategyEdits;
 int ignoreBefore = ignoreNotes;
 CHECK(RunAttackTarget(&lead,&leadBrain,&lead,2,true,true));
 CHECK(leadBrain.selected==2);
 CHECK(leadBrain.HasStrategy("stay",BOT_STATE_NON_COMBAT));
 CHECK(!leadBrain.dropped);
 CHECK(leadBrain.strategyEdits==editsBefore);
 CHECK(ignoreNotes==ignoreBefore);
 // An explicit order still takes the mob off the ignore list, drops stale movement orders and ends a stay.
 PlayerbotAI explicitBrain;
 int explicitIgnoreBefore = ignoreNotes;
 CHECK(RunAttackTarget(&lead,&explicitBrain,&lead,2,true,false));
 CHECK(ignoreNotes==explicitIgnoreBefore+1);
 CHECK(explicitBrain.dropped);
 CHECK(!explicitBrain.HasStrategy("stay",BOT_STATE_NON_COMBAT));
 std::cout<<"between-Keeper host regression: "<<failures<<" failures\n";
 return failures ? 1 : 0;
}
'''
        for key, value in [('SHOULD_HOLD',should_hold),('PARK',park),('ACTIVE',active),('RELEASE',release),('USEFUL',useful),('OWNERSHIP',ownership),('DISPATCH',dispatch),('ATTACK_TARGET',attack_target)]:
            code = code.replace(key, value)
        with tempfile.TemporaryDirectory(prefix='tb-attack-release-') as tmp:
            src = Path(tmp)/'test.cpp'; src.write_text(code)
            binary = Path(tmp)/'test'
            subprocess.run(['g++','-std=c++17','-O0',str(src),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

if __name__ == '__main__':
    unittest.main()
