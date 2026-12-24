// The part a Gijk user would write: no assembly at all. Everything hardware-specific comes from hw.h,
// which stands for std.hw and the code the compiler generates for @entry.
#include "hw.h"
static volatile u64 ticks;
static void put(char c){ hw_out8(0x3f8,c); }
static void puts_(const char*s){ while(*s) put(*s++); }
static void putn(u64 n){ char b[21]; int i=20; b[20]=0; do b[--i]='0'+n%10; while(n/=10); puts_(b+i); }
INTERRUPT void on_timer(struct frame*f){ // @interrupt; does real work so it uses many registers
  u64 h=ticks+1; for(u64 k=0;k<50;k++) h=h*31+(h>>7)*k+(h<<3); ticks=ticks+1+(h==0); hw_end_of_interrupt(); }
static u64 work(u64 rounds){ u64 a=1,b=2,c=3,d=4,e=5; for(u64 i=0;i<rounds;i++){ a=a*31+b; b^=c+i; c=(c<<5|c>>59)+d; d=d*17+e; e^=a>>3; } return a^b^c^d^e; }
void kmain(void){ puts_("booted in 64-bit mode\n"); hw_interrupts_off();
  u64 want=work(3000000); hw_set_handler(32,on_timer); hw_start_timer(100); hw_interrupts_on();
  u64 bad=0,runs=0; while(ticks<50){ bad+=work(3000000)!=want; runs++; } hw_interrupts_off();
  puts_("ticks "); putn(ticks); puts_(", calculations "); putn(runs); puts_(", wrong results "); putn(bad); puts_("\n"); hw_out8(0xf4,0); }
