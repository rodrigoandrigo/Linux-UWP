#include "../user/native_preemption.h"
#include "../user/native_region.h"
#include <cstdio>
#include <cstdlib>
using namespace moco::uwp;
#define CHECK(x) do{if(!(x))std::abort();}while(0)
int Filter(EXCEPTION_POINTERS* p,NativePreemptionClock* clock){return clock->Owns(*p->ExceptionRecord,*p->ContextRecord)?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH;}
int Loop(void(*f)(),NativePreemptionClock* clock){__try{f();return 0;}__except(Filter(GetExceptionInformation(),clock)){return 1;}}
int main(){
 std::atomic<bool> finished{false};std::thread watchdog([&]{for(unsigned n=0;n<1000&&!finished.load();++n)Sleep(10);if(!finished.load())std::_Exit(2);});
 NativeRegion code;CHECK(code.Allocate(65536));const unsigned char loop[]={0xeb,0xfe};CHECK(code.Write(0,loop,2)&&code.Protect(0,8192,NativeRegion::Access::ExecuteRead));
 const auto base=reinterpret_cast<std::uintptr_t>(code.Base());NativePreemptionClock clock;
 EXCEPTION_RECORD e{};CONTEXT c{};e.ExceptionCode=EXCEPTION_ACCESS_VIOLATION;e.NumberParameters=2;e.ExceptionInformation[0]=8;e.ExceptionInformation[1]=base;c.Rip=base;CHECK(!clock.Owns(e,c));
 for(unsigned n=0;n<20;++n){
  std::atomic<unsigned> parked{0};clock.Arm({{base,8192}},NativePreemptionClock::Time::now()+std::chrono::milliseconds(8));
  std::thread a([&]{parked+=Loop(reinterpret_cast<void(*)()>(base),&clock);});std::thread b([&]{parked+=Loop(reinterpret_cast<void(*)()>(base),&clock);});a.join();b.join();CHECK(parked==2);
  CHECK(*static_cast<unsigned char*>(code.Base())==0xeb);e.ExceptionInformation[0]=0;CHECK(!clock.Owns(e,c));e.ExceptionInformation[0]=8;e.ExceptionInformation[1]=base+8192;c.Rip=base+8192;CHECK(!clock.Owns(e,c));e.ExceptionInformation[1]=base;c.Rip=base;
  c.Rip=base+4094;e.ExceptionInformation[1]=base+4096;CHECK(clock.Owns(e,c));c.Rip=base;e.ExceptionInformation[1]=base;
  CHECK(clock.Stop()==0&&!clock.Owns(e,c));MEMORY_BASIC_INFORMATION m{};CHECK(VirtualQuery(code.Base(),&m,sizeof m)&&m.Protect==PAGE_EXECUTE_READ);
 }
 for(unsigned n=0;n<100;++n){clock.Arm({{base,8192}},NativePreemptionClock::Time::now()+std::chrono::seconds(10));CHECK(clock.Stop()==0);}
 bool rejected=false;try{clock.Arm({{base+1,4096}},NativePreemptionClock::Time::now());}catch(const std::invalid_argument&){rejected=true;}CHECK(rejected);
 finished=true;watchdog.join();
 puts("PASS: timed RX revocation parks two syscall-free loops, preserves reads, restores RX, rejects unrelated faults and cancels 100 arms");
}
