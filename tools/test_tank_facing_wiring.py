"""Compile the production face-away snapshot/action against small host doubles."""
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[1]
class TankFacing(unittest.TestCase):
    def test_target_switch_and_guards(self):
        source=(ROOT/'ai/playerbot/strategy/actions/MovementActions.cpp').read_text()
        start=source.index('namespace\n{\nstruct TankFacingSnapshot')
        body=source[start:source.index('\nbool MoveOutOfCollisionAction::Execute',start)]
        code=r'''
#include "ai/playerbot/policy/combat/TankFacingPolicy.h"
#include <set>
#include <vector>
#include <cassert>
using uint32=unsigned;constexpr int LINEOFSIGHT_ALL_CHECKS=0;
struct Event{};struct Group{};
unsigned reads=0, rays=0;
struct Config {bool tankFaceAway=true;} sPlayerbotAIConfig;
struct Unit {float x=0,y=0,z=0;bool alive=true,moving=false;Unit* victim=nullptr;void* map=(void*)1;
 float GetPositionX(){return x;}float GetPositionY(){return y;}float GetPositionZ(){return z;}
 bool IsCreature(){return true;}Unit* GetVictim(){return victim;}bool isMoving(){return moving;}
 void* GetMap(){return map;}bool IsWithinLOS(float,float,float,int){++rays;return true;}
};
struct Player:Unit {Group group;std::set<Unit*> attackers;
 Group* GetGroup(){return &group;}auto& getAttackers(){return attackers;}
 float GetMeleeRange(Unit*){return 6;}float GetDistance(Unit* u){return std::hypot(x-u->x,y-u->y);}
 bool IsWithinMeleeRange(Unit* u){return GetDistance(u)<=GetMeleeRange(u);}
 int GetMapId(){return 70;}float GetCollisionHeight(){return 2;}
};
Unit* current;Player tank,member;Unit first,second;
struct Value {Unit* Get(){return current;}};struct Context {Value value;template<class T>Value* GetValue(char const*){return &value;}};
namespace BotState {constexpr int BOT_STATE_COMBAT=0;}
struct PlayerbotAI {bool stay=false,runHold=false;bool RunHoldActive(){return runHold;}Context context;Player* GetBot(){++reads;return &tank;}bool IsTank(Player*){return true;}
 bool HasStrategy(char const* s,int){return std::string(s)=="tank face"||(stay&&std::string(s)=="stay");}
 Context* GetAiObjectContext(){return &context;}
};
struct Facade {bool IsAlive(Unit* u){return u->alive;}Unit* faced=nullptr;
 void SetFacingTo(Player*,Unit* u){faced=u;}
} sServerFacade;
std::vector<Player*> LiveGroupMembers(Group*){return {&tank,&member};}
unsigned now=100;namespace WorldTimer {unsigned getMSTime(){return now;}}
void LineHitPosition(void*,float,float,float,float&,float&,float&,float){}
bool SameLevelFloorHeight(void*,float,float,float,float&){return true;}
bool clipped=false;bool ClampMoveToBossAnchor(PlayerbotAI*,Player*,float& x,float&,float&){if(clipped)x=5;return true;}
bool SameLevelFloorHeight(void*,float,float,float,float&){return true;}
namespace ai {
bool TankFaceAwayNeeded(PlayerbotAI*);
struct TankFaceAwayAction {PlayerbotAI* ai;Player* bot=&tank;tankface::Memory facingMemory;int moves=0;float x=0,y=0;
 bool MoveTo(int,float a,float b,float){++moves;x=a;y=b;return true;}
 bool EndPointInCreatureAuraKeepout(float,float,float){return false;}
 bool Execute(Event&);
};}
using namespace ai;
'''+body+r'''
int main(){
 tank.x=5;member.x=10;first.y=-1;second.y=1;first.victim=second.victim=&tank;
 tank.attackers={&first,&second};current=&first;PlayerbotAI brain;TankFaceAwayAction action{&brain};Event event;
 assert(TankFaceAwayNeeded(&brain));assert(action.Execute(event));
 assert(sServerFacade.faced==&first);
 current=&second;assert(!action.Execute(event));assert(action.moves==1);
 assert(sServerFacade.faced==&first);
 now=4200;assert(action.Execute(event));assert(action.moves==2);
 assert(sServerFacade.faced==&second);
 // Endpoint resolution cannot undo the geometric safety checks.
 now=9000;clipped=true;sServerFacade.faced=nullptr;assert(!action.Execute(event));clipped=false;
 assert(sServerFacade.faced==nullptr);
 unsigned beforeReads=reads,beforeRays=rays;
 current=&first;now=11999;assert(!action.Execute(event));
 assert(reads==beforeReads && rays==beforeRays); // backoff precedes host snapshot and LOS
 now=12000;assert(action.Execute(event));assert(rays>beforeRays);
 now=17000;
 // A run stand is authoritative even with no combat stay strategy.
 brain.runHold=true;assert(!TankFaceAwayNeeded(&brain));assert(!action.Execute(event));brain.runHold=false;
 sPlayerbotAIConfig.tankFaceAway=false;assert(!TankFaceAwayNeeded(&brain));assert(!action.Execute(event));
 sPlayerbotAIConfig.tankFaceAway=true;assert(TankFaceAwayNeeded(&brain));
 current=&second;
 brain.stay=true;assert(!TankFaceAwayNeeded(&brain));assert(!action.Execute(event));brain.stay=false;
 second.victim=&member;assert(!action.Execute(event));second.victim=&tank;
 first.moving=true;assert(!action.Execute(event));first.moving=false;
 member.map=(void*)2;assert(!action.Execute(event));member.map=(void*)1;
 tank.x=action.x;tank.y=action.y;assert(!TankFaceAwayNeeded(&brain));
}
'''
        code=code.replace('#include <set>','#include <set>\n#include <string>')
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);(p/'test.cpp').write_text(code)
            subprocess.run(['g++','-std=c++17','-O0','-I',str(ROOT),str(p/'test.cpp'),'-o',str(p/'test')],check=True)
            subprocess.run([str(p/'test')],check=True)
    def test_trigger_uses_same_snapshot(self):
        source=(ROOT/'ai/playerbot/strategy/triggers/GenericTriggers.cpp').read_text()
        body=source.split('bool TankFaceNeededTrigger::IsActive()',1)[1].split('\nbool ',1)[0]
        self.assertIn('return TankFaceAwayNeeded(ai);',body)
if __name__=='__main__':unittest.main()
